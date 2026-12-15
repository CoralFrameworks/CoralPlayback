#include <coral/source/smoothstreaming/SmoothStreamingMediaSourceFactory.h>

#include <coral/drm/DrmKeySystem.h>
#include <coral/source/BaseMediaSource.h>
#include <coral/source/MediaItem.h>
#include <coral/source/MergingMediaSource.h>
#include <coral/source/SinglePeriodTimeline.h>
#include <coral/source/smoothstreaming/SmoothStreamingManifestParser.h>

#include "../hls/HlsSampleStreamWrapper.h"
#include "SsChunkCoreSource.h"
#include "SsLiveChunkSource.h"
#include "SsChunkSource.h"
#include "SmoothStreamingInitSegment.h"

#include <coral/source/chunk/ChunkMediaPeriod.h>
#include <coral/source/chunk/MultiStreamChunkMediaPeriod.h>
#include <coral/selection/TrackGroup.h>

#include <coral/media/Format.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

namespace coral {
namespace {

bool smoothChunkCoreEnabled() {
  const char* value = std::getenv("CORAL_USE_SS_CHUNK_CORE");
  return value == nullptr || std::string(value) != "0";
}

std::vector<uint8_t> readAll(const std::string& url, const AVDataSourceFactory& factory) {
  std::vector<uint8_t> data;
  if (url.empty() || factory == nullptr) {
    return data;
  }
  auto source = factory(url);
  if (source == nullptr || !source->open(url)) {
    return data;
  }
  std::vector<uint8_t> chunk(64U * 1024U);
  long position = 0;
  while (true) {
    const int read = source->readAt(position, chunk.data(), 0, chunk.size());
    if (read <= 0) {
      break;
    }
    data.insert(data.end(), chunk.begin(), chunk.begin() + read);
    position += read;
  }
  source->close();
  return data;
}

class SmoothStreamingMediaSource final : public BaseMediaSource {
public:
  SmoothStreamingMediaSource(std::shared_ptr<MediaItem> mediaItem,
      std::string manifestUrl,
      std::string streamType,
      AVDataSourceFactory dataSourceFactory,
      std::shared_ptr<DrmSessionManager> drmSessionManager,
      std::shared_ptr<DrmSessionManagerProvider> drmSessionManagerProvider = nullptr,
      int qualityIndex = -1)
      : mediaItem_(std::move(mediaItem)),
        manifestUrl_(std::move(manifestUrl)),
        streamType_(std::move(streamType)),
        dataSourceFactory_(std::move(dataSourceFactory)),
        drmSessionManager_(std::move(drmSessionManager)),
        drmSessionManagerProvider_(std::move(drmSessionManagerProvider)) {
    const auto data = readAll(manifestUrl_, dataSourceFactory_);
    if (data.empty()) {
      return;
    }
    const auto manifest = SmoothStreamingManifestParser::parse(
        manifestUrl_, std::string(data.begin(), data.end()));
    isLive_ = manifest.isLive;
    const auto stream = std::find_if(manifest.streams.begin(), manifest.streams.end(),
        [this](const SmoothStreamIndex& candidate) { return candidate.type == streamType_; });
    if (stream == manifest.streams.end() || stream->qualities.empty() ||
        stream->fragments.empty()) {
      return;
    }
    const bool audio = streamType_ == "audio";
    const bool text = streamType_ == "text";
    std::vector<uint8_t> pssh;
    if (manifest.isProtected()) {
      pssh = buildSmoothStreamingPssh(
          manifest.protectionSystemId, manifest.protectionData);
    }
    const size_t qualityCount = (audio || text) ? 1 : stream->qualities.size();
    const size_t firstQuality = qualityIndex >= 0
        ? std::min(static_cast<size_t>(qualityIndex), qualityCount - 1)
        : 0;
    const size_t lastQuality = qualityIndex >= 0 ? firstQuality + 1 : qualityCount;
    firstQuality_ = firstQuality;
    for (size_t q = firstQuality; q < lastQuality; ++q) {
      SsChunkSource chunks(*stream);
      chunks.selectQuality(q);
      std::vector<HlsSegment> segments;
      for (size_t i = 0; i < chunks.getChunkCount(); ++i) {
        const auto chunk = chunks.getChunk(i);
        HlsSegment segment;
        segment.uri = chunk.uri;
        segment.startTimeUs = chunk.startTimeUs;
        segment.durationUs = chunk.durationUs;
        segment.sequence = static_cast<int64_t>(i);
        segments.push_back(std::move(segment));
      }
      const auto& quality = stream->qualities[q];
      SegmentVariant variant{std::move(segments), std::string(), quality.bitrate, {},
          audio ? MediaType::kMediaTypeAudio
                : (text ? MediaType::kMediaTypeSubtitle : MediaType::kMediaTypeVideo)};
      if (audio) {
        variant.codecs = "mp4a.40.2";
        variant.initializationData = buildSmoothStreamingAudioInitSegment(
            *stream, quality, manifest.durationTicks, manifest.timescale);
      } else if (text) {
        variant.codecs = quality.fourCC;
        variant.language = stream->language;
      } else {
        variant.width = quality.width;
        variant.height = quality.height;
        variant.initializationData = buildSmoothStreamingVideoInitSegment(
            *stream, quality, manifest.durationTicks, manifest.timescale);
      }
      if (!pssh.empty()) {
        DrmSchemeInitData scheme;
        scheme.type = drmKeySystemUri(DrmKeySystem::kPlayReady);
        scheme.data = pssh;
        variant.drmInitData.add(std::move(scheme));
      }
      variants_.push_back(std::move(variant));
    }
    durationUs_ = manifest.getDurationUs();
    dvrWindowUs_ = manifest.getDvrWindowUs();
    if (isLive_ && dvrWindowUs_ > 0) {
      timeline_ = std::make_shared<SinglePeriodTimeline>(
          dvrWindowUs_, dvrWindowUs_, 0,
          std::max<int64_t>(0, durationUs_ - dvrWindowUs_), false, true, true, mediaItem_);
    } else {
      timeline_ = std::make_shared<SinglePeriodTimeline>(
          durationUs_, true, false, false, mediaItem_);
    }
  }

  ~SmoothStreamingMediaSource() override {
    refreshStop_ = true;
    if (refreshThread_.joinable()) {
      refreshThread_.join();
    }
  }

  [[nodiscard]] const std::shared_ptr<MediaItem>& getMediaItem() const override {
    return mediaItem_;
  }
  [[nodiscard]] const std::shared_ptr<Timeline>& getInitialTimeline() const override {
    return timeline_;
  }

  [[nodiscard]] const std::vector<SegmentVariant>& getVariants() const { return variants_; }
  [[nodiscard]] bool isLive() const { return isLive_; }
  [[nodiscard]] int64_t getDurationUs() const { return durationUs_; }

protected:
  void prepareSourceInternal() override {
    if (timeline_ != nullptr) {
      refreshSourceInfo(timeline_);
    }
    startRefreshThread();
  }

  std::shared_ptr<MediaPeriod> createPeriod(MediaPeriodId id,
      const std::shared_ptr<Allocator>& allocator,
      int64_t startPositionUs) override {
    static_cast<void>(id);
    static_cast<void>(startPositionUs);
    if (variants_.empty()) {
      return nullptr;
    }
    DrmInitData drmInitData;
    for (const auto& variant : variants_) {
      if (!variant.drmInitData.isEmpty()) {
        drmInitData = variant.drmInitData;
        break;
      }
    }
    auto drmManager = drmSessionManagerProvider_ != nullptr
        ? drmSessionManagerProvider_->get(drmInitData)
        : drmSessionManager_;
    if (isLive_) {
      std::vector<SsLiveVariant> liveVariants;
      std::vector<std::shared_ptr<MediaFormat>> liveFormats;
      for (const auto& variant : variants_) {
        liveVariants.push_back(SsLiveVariant{variant.initializationData, variant.segments});
        auto format = variant.mediaType == MediaType::kMediaTypeVideo
            ? MediaFormat::CreateVideoFormat("video/mp4", variant.width, variant.height)
            : (variant.mediaType == MediaType::kMediaTypeSubtitle
                  ? MediaFormat::CreateSubtitleFormat("application/ttml+xml")
                  : MediaFormat::CreateAudioFormat("audio/mp4", 0, 0));
        format->setCodecs(variant.codecs);
        format->setAverageBitrate(static_cast<int>(variant.bandwidth));
        liveFormats.push_back(std::move(format));
      }
      auto liveSource = std::make_shared<SsLiveChunkSource>(
          std::move(liveVariants), dataSourceFactory_);
      liveChunkSource_ = liveSource;
      startRefreshThread();
      auto group = std::make_shared<TrackGroup>(variants_.front().mediaType, liveFormats);
      auto period = std::make_shared<ChunkMediaPeriod>(
          liveSource, variants_.front().mediaType, allocator, group,
          drmManager, drmInitData);
      periods_.push_back(period);
      return period;
    }
    {
      std::vector<SsChunkCoreVariant> chunkVariants;
      std::vector<std::shared_ptr<MediaFormat>> formats;
      for (const auto& variant : variants_) {
        SsChunkCoreVariant chunkVariant;
        chunkVariant.initializationData = variant.initializationData;
        chunkVariant.fragments = variant.segments;
        chunkVariants.push_back(std::move(chunkVariant));
        auto format = variant.mediaType == MediaType::kMediaTypeVideo
            ? MediaFormat::CreateVideoFormat("video/mp4", variant.width, variant.height)
            : (variant.mediaType == MediaType::kMediaTypeSubtitle
                  ? MediaFormat::CreateSubtitleFormat("application/ttml+xml")
                  : MediaFormat::CreateAudioFormat("audio/mp4", 0, 0));
        format->setCodecs(variant.codecs);
        format->setAverageBitrate(static_cast<int>(variant.bandwidth));
        formats.push_back(std::move(format));
      }
      auto source = std::make_shared<SsChunkCoreSource>(
          std::move(chunkVariants), dataSourceFactory_, isLive_);
      chunkSource_ = source;
      startRefreshThread();
      auto group = std::make_shared<TrackGroup>(variants_.front().mediaType, formats);
      auto period = std::make_shared<ChunkMediaPeriod>(
          source, variants_.front().mediaType, allocator, group,
          drmManager, drmInitData);
      periods_.push_back(period);
      return period;
    }
  }

  void releasePeriod(const std::shared_ptr<MediaPeriod>& mediaPeriod) override {
    periods_.erase(std::remove(periods_.begin(), periods_.end(), mediaPeriod), periods_.end());
  }

  void releaseSourceInternal() override {
    refreshStop_ = true;
    if (refreshThread_.joinable()) {
      refreshThread_.join();
    }
    periods_.clear();
  }

private:
  void startRefreshThread() {
    if (!isLive_ || (chunkSource_ == nullptr && liveChunkSource_ == nullptr) ||
        refreshThread_.joinable()) {
      return;
    }
    refreshStop_ = false;
    refreshThread_ = std::thread([this] {
      while (!refreshStop_) {
        const auto data = readAll(manifestUrl_, dataSourceFactory_);
        if (!data.empty()) {
          const auto manifest = SmoothStreamingManifestParser::parse(
              manifestUrl_, std::string(data.begin(), data.end()));
          const auto stream = std::find_if(manifest.streams.begin(), manifest.streams.end(),
              [this](const SmoothStreamIndex& candidate) {
                return candidate.type == streamType_;
              });
          if (stream != manifest.streams.end()) {
            for (size_t quality = 0; quality < stream->qualities.size(); ++quality) {
              std::vector<HlsSegment> fragments;
              for (size_t i = 0; i < stream->fragments.size(); ++i) {
                HlsSegment segment;
                segment.uri = stream->buildRequestUri(quality, i);
                segment.startTimeUs = stream->getChunkStartUs(i);
                segment.durationUs = stream->getChunkDurationUs(i);
                fragments.push_back(std::move(segment));
              }
              if (quality >= firstQuality_ &&
                  quality < firstQuality_ + variants_.size()) {
                if (liveChunkSource_ != nullptr) {
                  liveChunkSource_->appendFragments(quality - firstQuality_, fragments);
                } else if (chunkSource_ != nullptr) {
                  chunkSource_->appendFragments(quality - firstQuality_, fragments);
                }
              }
            }
          }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1000));
      }
    });
  }

  std::shared_ptr<MediaItem> mediaItem_;
  std::string manifestUrl_;
  std::string streamType_;
  AVDataSourceFactory dataSourceFactory_;
  std::shared_ptr<DrmSessionManager> drmSessionManager_;
  std::shared_ptr<DrmSessionManagerProvider> drmSessionManagerProvider_;
  std::vector<SegmentVariant> variants_;
  int64_t durationUs_ = 0;
  int64_t dvrWindowUs_ = 0;
  std::shared_ptr<Timeline> timeline_;
  std::vector<std::shared_ptr<MediaPeriod>> periods_;
  std::shared_ptr<SsChunkCoreSource> chunkSource_;
  std::shared_ptr<SsLiveChunkSource> liveChunkSource_;
  bool isLive_ = false;
  size_t firstQuality_ = 0;
  std::atomic<bool> refreshStop_{false};
  std::thread refreshThread_;
};

/** One Smooth stream type (video/audio/text) and all of its quality variants. */
struct SmoothGroup final {
  std::vector<SegmentVariant> variants;
  MediaType mediaType = MediaType::kMediaTypeVideo;
};

/** A Smooth period containing video, audio and text streams as one multi-stream period. */
class SmoothMultiStreamMediaSource final : public BaseMediaSource {
public:
  SmoothMultiStreamMediaSource(std::shared_ptr<MediaItem> mediaItem,
      std::vector<SmoothGroup> groups,
      AVDataSourceFactory dataSourceFactory,
      std::shared_ptr<DrmSessionManager> drmSessionManager,
      std::shared_ptr<DrmSessionManagerProvider> drmSessionManagerProvider,
      bool isLive,
      int64_t durationUs)
      : mediaItem_(std::move(mediaItem)),
        groups_(std::move(groups)),
        dataSourceFactory_(std::move(dataSourceFactory)),
        drmSessionManager_(std::move(drmSessionManager)),
        drmSessionManagerProvider_(std::move(drmSessionManagerProvider)),
        isLive_(isLive),
        manifestUrl_(mediaItem_ != nullptr ? mediaItem_->getUrl() : std::string()) {
    const int64_t timelineDurationUs =
        isLive_ ? std::max<int64_t>(durationUs, 120'000'000) : durationUs;
    timeline_ = isLive_
        ? std::make_shared<SinglePeriodTimeline>(timelineDurationUs, timelineDurationUs, 0,
              std::max<int64_t>(0, timelineDurationUs - 2'000'000), false, true, true, mediaItem_)
        : std::make_shared<SinglePeriodTimeline>(durationUs, true, false, false, mediaItem_);
  }

  [[nodiscard]] const std::shared_ptr<MediaItem>& getMediaItem() const override {
    return mediaItem_;
  }
  [[nodiscard]] const std::shared_ptr<Timeline>& getInitialTimeline() const override {
    return timeline_;
  }

protected:
  void prepareSourceInternal() override {
    if (timeline_ != nullptr) {
      refreshSourceInfo(timeline_);
    }
  }

public:
  ~SmoothMultiStreamMediaSource() override {
    refreshStop_ = true;
    if (refreshThread_.joinable()) {
      refreshThread_.join();
    }
  }

  std::shared_ptr<MediaPeriod> createPeriod(MediaPeriodId, const std::shared_ptr<Allocator>& allocator,
      int64_t) override {
    std::vector<ChunkMediaStream> streams;
    sources_.clear();
    for (const auto& group : groups_) {
      if (group.variants.empty()) {
        continue;
      }
      std::vector<SsChunkCoreVariant> chunkVariants;
      std::vector<std::shared_ptr<MediaFormat>> formats;
      for (const auto& variant : group.variants) {
        SsChunkCoreVariant chunkVariant;
        chunkVariant.initializationData = variant.initializationData;
        chunkVariant.fragments = variant.segments;
        chunkVariants.push_back(std::move(chunkVariant));
        auto format = group.mediaType == MediaType::kMediaTypeVideo
            ? MediaFormat::CreateVideoFormat("video/mp4", variant.width, variant.height)
            : (group.mediaType == MediaType::kMediaTypeSubtitle
                  ? MediaFormat::CreateSubtitleFormat("application/ttml+xml")
                  : MediaFormat::CreateAudioFormat("audio/mp4", 0, 0));
        format->setCodecs(variant.codecs);
        format->setLanguage(variant.language);
        format->setAverageBitrate(variant.bandwidth);
        formats.push_back(std::move(format));
      }
      auto source = std::make_shared<SsChunkCoreSource>(
          std::move(chunkVariants), dataSourceFactory_, isLive_);
      sources_.push_back(source);
      ChunkMediaStream stream;
      stream.mediaType = group.mediaType;
      stream.chunkSource = source;
      stream.trackGroup = std::make_shared<TrackGroup>(group.mediaType, formats);
      DrmInitData drmInitData;
      for (const auto& variant : group.variants) {
        if (!variant.drmInitData.isEmpty()) {
          drmInitData = variant.drmInitData;
          break;
        }
      }
      stream.drmSessionManager = drmSessionManagerProvider_ != nullptr
          ? drmSessionManagerProvider_->get(drmInitData)
          : drmSessionManager_;
      stream.drmInitData = drmInitData;
      streams.push_back(std::move(stream));
    }
    auto period = std::make_shared<MultiStreamChunkMediaPeriod>(std::move(streams), allocator);
    periods_.push_back(period);
    startRefreshThread();
    return period;
  }

  void releasePeriod(const std::shared_ptr<MediaPeriod>& period) override {
    if (period != nullptr) {
      period->release();
    }
    periods_.erase(std::remove(periods_.begin(), periods_.end(), period), periods_.end());
  }

  void releaseSourceInternal() override {
    refreshStop_ = true;
    if (refreshThread_.joinable()) {
      refreshThread_.join();
    }
    for (const auto& period : periods_) {
      period->release();
    }
    periods_.clear();
  }

private:
  void startRefreshThread() {
    if (!isLive_ || refreshThread_.joinable() || sources_.empty()) {
      return;
    }
    refreshStop_ = false;
    refreshThread_ = std::thread([this] {
      while (!refreshStop_) {
        const auto data = readAll(manifestUrl_, dataSourceFactory_);
        if (!data.empty()) {
          const auto manifest = SmoothStreamingManifestParser::parse(
              manifestUrl_, std::string(data.begin(), data.end()));
          for (size_t groupIndex = 0; groupIndex < groups_.size() &&
               groupIndex < sources_.size(); ++groupIndex) {
            const auto& group = groups_[groupIndex];
            if (group.variants.empty()) {
              continue;
            }
            const std::string streamType =
                group.mediaType == MediaType::kMediaTypeVideo
                    ? "video"
                    : (group.mediaType == MediaType::kMediaTypeSubtitle ? "text" : "audio");
            const auto stream = std::find_if(manifest.streams.begin(), manifest.streams.end(),
                [&streamType](const SmoothStreamIndex& candidate) {
                  return candidate.type == streamType;
                });
            if (stream == manifest.streams.end()) {
              continue;
            }
            for (size_t variantIndex = 0; variantIndex < group.variants.size();
                 ++variantIndex) {
              SsChunkSource chunks(*stream);
              chunks.selectQuality(std::min(variantIndex, stream->qualities.size() - 1));
              std::vector<HlsSegment> fragments;
              for (size_t i = 0; i < chunks.getChunkCount(); ++i) {
                const auto chunk = chunks.getChunk(i);
                HlsSegment segment;
                segment.uri = chunk.uri;
                segment.startTimeUs = chunk.startTimeUs;
                segment.durationUs = chunk.durationUs;
                segment.sequence = static_cast<int64_t>(i);
                fragments.push_back(std::move(segment));
              }
              sources_[groupIndex]->appendFragments(variantIndex, fragments);
            }
          }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1000));
      }
    });
  }

  std::shared_ptr<MediaItem> mediaItem_;
  std::string manifestUrl_;
  std::vector<SmoothGroup> groups_;
  AVDataSourceFactory dataSourceFactory_;
  std::shared_ptr<DrmSessionManager> drmSessionManager_;
  std::shared_ptr<DrmSessionManagerProvider> drmSessionManagerProvider_;
  bool isLive_ = false;
  std::shared_ptr<Timeline> timeline_;
  std::vector<std::shared_ptr<MediaPeriod>> periods_;
  std::vector<std::shared_ptr<SsChunkCoreSource>> sources_;
  std::atomic<bool> refreshStop_{false};
  std::thread refreshThread_;
};

} // namespace

bool SmoothStreamingMediaSourceFactory::exportLocalVideoMp4(const std::string& manifestUrl,
    const std::string& outputPath, const size_t maxFragments,
    AVDataSourceFactory dataSourceFactory) {
  if (manifestUrl.empty() || outputPath.empty()) {
    return false;
  }
  if (dataSourceFactory == nullptr) {
    dataSourceFactory = createDefaultDataSourceFactory();
  }
  const auto manifestData = readAll(manifestUrl, dataSourceFactory);
  if (manifestData.empty()) {
    return false;
  }
  const auto manifest = SmoothStreamingManifestParser::parse(
      manifestUrl, std::string(manifestData.begin(), manifestData.end()));
  const auto stream = std::find_if(manifest.streams.begin(), manifest.streams.end(),
      [](const SmoothStreamIndex& candidate) { return candidate.type == "video"; });
  if (stream == manifest.streams.end() || stream->qualities.empty() ||
      stream->fragments.empty()) {
    return false;
  }
  SsChunkSource chunks(*stream);
  chunks.selectQuality(0);
  const auto& quality = stream->qualities.front();
  auto init = buildSmoothStreamingVideoInitSegment(
      *stream, quality, manifest.durationTicks, manifest.timescale);
  if (init.empty()) {
    return false;
  }
  std::vector<uint8_t> pssh;
  if (manifest.isProtected()) {
    pssh = buildSmoothStreamingPssh(manifest.protectionSystemId, manifest.protectionData);
    // Media Foundation exposes a local fMP4 as a native source only when the pssh is part of
    // moov. A top-level pssh is legal ISO-BMFF but this source resolver ignores it.
    for (size_t boxStart = 0; boxStart + 8 <= init.size();) {
      const uint32_t boxSize = (static_cast<uint32_t>(init[boxStart]) << 24) |
          (static_cast<uint32_t>(init[boxStart + 1]) << 16) |
          (static_cast<uint32_t>(init[boxStart + 2]) << 8) | init[boxStart + 3];
      if (boxSize < 8 || boxStart + boxSize > init.size()) {
        break;
      }
      const std::string type(init.begin() + boxStart + 4, init.begin() + boxStart + 8);
      if (type == "moov") {
        const uint32_t combined = boxSize + static_cast<uint32_t>(pssh.size());
        std::vector<uint8_t> merged;
        merged.reserve(init.size() + pssh.size());
        merged.insert(merged.end(), init.begin(), init.begin() + boxStart);
        merged.insert(merged.end(), {static_cast<uint8_t>(combined >> 24),
            static_cast<uint8_t>(combined >> 16), static_cast<uint8_t>(combined >> 8),
            static_cast<uint8_t>(combined)});
        merged.insert(merged.end(), init.begin() + boxStart + 4, init.begin() + boxStart + boxSize);
        merged.insert(merged.end(), pssh.begin(), pssh.end());
        merged.insert(merged.end(), init.begin() + boxStart + boxSize, init.end());
        init = std::move(merged);
        break;
      }
      boxStart += boxSize;
    }
  }
  std::ofstream output(outputPath, std::ios::binary | std::ios::trunc);
  if (!output) {
    return false;
  }
  output.write(reinterpret_cast<const char*>(init.data()), static_cast<std::streamsize>(init.size()));
  const size_t count = maxFragments == 0
      ? chunks.getChunkCount()
      : std::min(maxFragments, chunks.getChunkCount());
  for (size_t i = 0; i < count; ++i) {
    const auto fragment = readAll(chunks.getChunk(i).uri, dataSourceFactory);
    if (fragment.empty()) {
      return false;
    }
    output.write(reinterpret_cast<const char*>(fragment.data()),
        static_cast<std::streamsize>(fragment.size()));
  }
  return output.good();
}

SmoothStreamingMediaSourceFactory::SmoothStreamingMediaSourceFactory(
    AVDataSourceFactory dataSourceFactory,
    std::shared_ptr<DrmSessionManager> drmSessionManager) noexcept
    : SmoothStreamingMediaSourceFactory(
          std::move(dataSourceFactory), std::move(drmSessionManager), nullptr) {
}

SmoothStreamingMediaSourceFactory::SmoothStreamingMediaSourceFactory(
    AVDataSourceFactory dataSourceFactory,
    std::shared_ptr<DrmSessionManager> drmSessionManager,
    std::shared_ptr<DrmSessionManagerProvider> drmSessionManagerProvider) noexcept
    : dataSourceFactory_(dataSourceFactory != nullptr
              ? std::move(dataSourceFactory)
              : createDefaultDataSourceFactory()),
      drmSessionManager_(std::move(drmSessionManager)),
      drmSessionManagerProvider_(std::move(drmSessionManagerProvider)) {}

std::shared_ptr<MediaSource> SmoothStreamingMediaSourceFactory::createMediaSource(
    const std::shared_ptr<MediaItem>& mediaItem) {
  if (mediaItem == nullptr) {
    return nullptr;
  }
  bool hasTextStream = false;
  const auto manifestData = readAll(mediaItem->getUrl(), dataSourceFactory_);
  if (!manifestData.empty()) {
    const auto manifest = SmoothStreamingManifestParser::parse(
        mediaItem->getUrl(), std::string(manifestData.begin(), manifestData.end()));
    if (manifest.isProtected()) {
      return nullptr;
    }
    const auto video = std::find_if(manifest.streams.begin(), manifest.streams.end(),
        [](const SmoothStreamIndex& stream) { return stream.type == "video"; });
    hasTextStream = std::any_of(manifest.streams.begin(), manifest.streams.end(),
        [](const SmoothStreamIndex& stream) { return stream.type == "text"; });
  }
  std::vector<std::shared_ptr<MediaSource>> sources;
  {
    // One video source exposes every quality to the chunk source, so a later
    // selectRepresentation call can switch quality without rebuilding the timeline.
    sources.push_back(std::make_shared<SmoothStreamingMediaSource>(
        mediaItem, mediaItem->getUrl(), "video", dataSourceFactory_, drmSessionManager_,
        drmSessionManagerProvider_, -1));
    sources.push_back(std::make_shared<SmoothStreamingMediaSource>(
        mediaItem, mediaItem->getUrl(), "audio", dataSourceFactory_, drmSessionManager_,
        drmSessionManagerProvider_));
    if (hasTextStream) {
      sources.push_back(std::make_shared<SmoothStreamingMediaSource>(
          mediaItem, mediaItem->getUrl(), "text", dataSourceFactory_, drmSessionManager_,
          drmSessionManagerProvider_));
    }
  }
  if (sources.size() > 1) {
    std::vector<SmoothGroup> groups;
    bool allChunkSources = true;
    int64_t durationUs = 0;
    bool isLive = false;
    for (const auto& source : sources) {
      auto smoothSource = std::dynamic_pointer_cast<SmoothStreamingMediaSource>(source);
      if (smoothSource == nullptr) {
        allChunkSources = false;
        break;
      }
      if (smoothSource->getVariants().empty()) {
        continue;
      }
      if (smoothSource->isLive()) {
        allChunkSources = false;
        break;
      }

      SmoothGroup group;
      group.variants = smoothSource->getVariants();
      group.mediaType = group.variants.front().mediaType;
      groups.push_back(std::move(group));
      durationUs = std::max(durationUs, smoothSource->getDurationUs());
      isLive = isLive || smoothSource->isLive();
    }
    if (allChunkSources && !groups.empty()) {
      return std::make_shared<SmoothMultiStreamMediaSource>(mediaItem,
          std::move(groups), dataSourceFactory_, drmSessionManager_, drmSessionManagerProvider_,
          isLive, durationUs);
    }
  }
  return std::make_shared<MergingMediaSource>(std::move(sources));
}

} // namespace coral
