#include "HlsChunkCoreMediaSource.h"

#include <coral/source/chunk/MultiStreamChunkMediaPeriod.h>
#include <coral/source/hls/HlsContentSteeringClient.h>
#include <coral/source/hls/HlsTimestampAdjusterProvider.h>

#include "HlsPlaylistTracker.h"

#include <coral/source/SinglePeriodTimeline.h>
#include <coral/source/chunk/BundledChunkExtractor.h>
#include <coral/source/chunk/ChunkMediaPeriod.h>
#include <coral/source/chunk/ContainerMediaChunk.h>
#include <coral/media/CryptoDecryptor.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <mutex>
#include <thread>
#include <utility>

namespace coral {
namespace {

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

std::vector<uint8_t> readRange(const std::string& url,
    const AVDataSourceFactory& factory,
    const int64_t rangeStart,
    const int64_t rangeLength) {
  if (url.empty() || factory == nullptr) {
    return {};
  }
  auto source = factory(url);
  if (source == nullptr || !source->open(url)) {
    return {};
  }
  std::vector<uint8_t> data;
  const long length = rangeLength > 0 ? static_cast<long>(rangeLength) : -1;
  const long start = rangeStart > 0 ? static_cast<long>(rangeStart) : 0;
  std::vector<uint8_t> chunk(64U * 1024U);
  long position = 0;
  while (length < 0 || position < length) {
    const size_t wanted = length < 0
        ? chunk.size()
        : std::min<size_t>(chunk.size(), static_cast<size_t>(length - position));
    const int read = source->readAt(start + position, chunk.data(), 0, wanted);
    if (read <= 0) {
      break;
    }
    data.insert(data.end(), chunk.begin(), chunk.begin() + read);
    position += read;
  }
  source->close();
  return data;
}

std::mutex g_keyCacheMutex;
std::map<std::string, std::vector<uint8_t>> g_keyCache;
std::mutex g_initCacheMutex;
std::map<std::string, std::vector<uint8_t>> g_initCache;

std::vector<uint8_t> readInitializationCached(const std::string& uri,
    const int64_t rangeStart, const int64_t rangeLength,
    const AVDataSourceFactory& factory) {
  if (uri.empty()) {
    return {};
  }
  const std::string key = uri + ":" + std::to_string(rangeStart) + ":" +
      std::to_string(rangeLength);
  {
    std::lock_guard<std::mutex> lock(g_initCacheMutex);
    const auto found = g_initCache.find(key);
    if (found != g_initCache.end()) {
      return found->second;
    }
  }
  auto data = readRange(uri, factory, rangeStart, rangeLength);
  if (!data.empty()) {
    std::lock_guard<std::mutex> lock(g_initCacheMutex);
    g_initCache[key] = data;
  }
  return data;
}

std::vector<uint8_t> readKeyCached(const std::string& uri,
    const AVDataSourceFactory& factory) {
  {
    std::lock_guard<std::mutex> lock(g_keyCacheMutex);
    const auto found = g_keyCache.find(uri);
    if (found != g_keyCache.end()) {
      return found->second;
    }
  }
  auto key = readAll(uri, factory);
  if (key.size() >= 16) {
    std::lock_guard<std::mutex> lock(g_keyCacheMutex);
    g_keyCache[uri] = key;
  }
  return key;
}

std::vector<uint8_t> parseIv(const std::string& text) {
  std::vector<uint8_t> iv;
  std::string value = text;
  if (value.rfind("0x", 0) == 0 || value.rfind("0X", 0) == 0) {
    value = value.substr(2);
  }
  for (size_t i = 0; i + 1 < value.size(); i += 2) {
    char buffer[3] = {value[i], value[i + 1], 0};
    iv.push_back(static_cast<uint8_t>(std::strtol(buffer, nullptr, 16)));
  }
  return iv;
}

std::vector<uint8_t> sequenceIv(const int64_t sequence) {
  std::vector<uint8_t> iv(16, 0);
  uint64_t value = static_cast<uint64_t>(sequence);
  for (int i = 15; i >= 0 && value != 0; --i) {
    iv[static_cast<size_t>(i)] = static_cast<uint8_t>(value & 0xFF);
    value >>= 8;
  }
  return iv;
}

/** Materializes one HLS segment: optional AES-128 decryption, then optional init prefix. */
class HlsSegmentDataSource final : public AVDataSource {
public:
  HlsSegmentDataSource(HlsSegment segment,
      std::vector<uint8_t> initialization,
      AVDataSourceFactory factory)
      : segment_(std::move(segment)),
        initialization_(std::move(initialization)),
        factory_(std::move(factory)) {
  }

  bool open(const std::string& uri) override {
    uri_ = uri;
    std::vector<uint8_t> data = readRange(segment_.uri, factory_, segment_.rangeStart,
        segment_.rangeLength);
    if (data.empty()) {
      return false;
    }
    if (segment_.key.method == "AES-128") {
      const auto key = readKeyCached(segment_.key.uri, factory_);
      if (key.size() < 16) {
        return false;
      }
      auto iv = parseIv(segment_.key.iv);
      if (iv.empty()) {
        iv = sequenceIv(segment_.sequence);
      }
      data = Aes128CbcDecryptor::decrypt(key, iv, data);
      if (data.empty()) {
        return false;
      }
    }
    std::vector<uint8_t> prefix = initialization_;
    if (prefix.empty() && !segment_.initializationUri.empty()) {
      prefix = readInitializationCached(segment_.initializationUri,
          segment_.initializationRangeStart, segment_.initializationRangeLength, factory_);
    }
    if (!prefix.empty()) {
      data.insert(data.begin(), prefix.begin(), prefix.end());
    }
    delegate_ = std::make_shared<AVByteArrayDataSource>(std::move(data));
    return delegate_->open(uri);
  }

  int readAt(const long position, uint8_t* buffer, const size_t offset,
      const size_t length) override {
    return delegate_ != nullptr ? delegate_->readAt(position, buffer, offset, length) : 0;
  }
  [[nodiscard]] long getLength() const override {
    return delegate_ != nullptr ? delegate_->getLength() : -1;
  }
  [[nodiscard]] const std::string& getUri() const override { return uri_; }
  void close() override {
    if (delegate_ != nullptr) {
      delegate_->close();
    }
  }
  [[nodiscard]] bool isOpen() const override {
    return delegate_ != nullptr && delegate_->isOpen();
  }

private:
  HlsSegment segment_;
  std::vector<uint8_t> initialization_;
  AVDataSourceFactory factory_;
  std::shared_ptr<AVDataSource> delegate_;
  std::string uri_;
};
std::vector<std::shared_ptr<Chunk>> buildSegmentChunks(const HlsChunkVariant& variant,
    const std::vector<HlsSegment>& segments,
    const std::vector<uint8_t>& initialization,
    const AVDataSourceFactory& factory,
    int64_t startUs,
    const std::shared_ptr<HlsTimestampAdjusterProvider>& adjusterProvider) {
  std::vector<std::shared_ptr<Chunk>> chunks;
  int64_t index = 0;
  for (const auto& segment : segments) {
    int64_t segmentStartUs = segment.startTimeUs >= 0 ? segment.startTimeUs : startUs;
    if (segment.gap) {
      startUs = segmentStartUs + segment.durationUs;
      continue;
    }
    if (!segment.parts.empty()) {
      for (const auto& part : segment.parts) {
        if (part.isPreload || part.uri.empty()) {
          continue;
        }
        if (part.gap) {
          segmentStartUs += part.durationUs;
          continue;
        }
        HlsSegment partSegment = segment;
        partSegment.uri = part.uri;
        partSegment.rangeStart = part.rangeStart;
        partSegment.rangeLength = part.rangeLength;
        partSegment.durationUs = part.durationUs;
        auto segmentFactory = [partSegment, initialization, factory](const std::string&) {
          return std::shared_ptr<AVDataSource>(
              std::make_shared<HlsSegmentDataSource>(partSegment, initialization, factory));
        };
        auto chunk = std::make_shared<ContainerMediaChunk>(partSegment.uri,
            partSegment.rangeStart, partSegment.rangeLength, nullptr, segmentStartUs,
            segmentStartUs + part.durationUs, Definitions::kTimeUnset, Definitions::kTimeUnset,
            index, 70'000 + index, std::make_shared<BundledChunkExtractor>(), segmentFactory);
        if (adjusterProvider != nullptr) {
          chunk->setTimestampAdjuster(
              adjusterProvider->getAdjuster(partSegment.discontinuitySequence));
        }
        chunks.push_back(std::move(chunk));
        segmentStartUs += part.durationUs;
        ++index;
      }
      startUs = segmentStartUs;
      continue;
    }
    auto segmentFactory = [segment, initialization, factory](const std::string&) {
      return std::shared_ptr<AVDataSource>(
          std::make_shared<HlsSegmentDataSource>(segment, initialization, factory));
    };
    auto chunk = std::make_shared<ContainerMediaChunk>(segment.uri, segment.rangeStart,
        segment.rangeLength, nullptr, segmentStartUs, segmentStartUs + segment.durationUs,
        Definitions::kTimeUnset, Definitions::kTimeUnset, index, 70'000 + index,
        std::make_shared<BundledChunkExtractor>(), segmentFactory);
    if (adjusterProvider != nullptr) {
      chunk->setTimestampAdjuster(
          adjusterProvider->getAdjuster(segment.discontinuitySequence));
    }
    chunks.push_back(std::move(chunk));
    startUs = segmentStartUs + segment.durationUs;
    ++index;
  }
  return chunks;
}

} // namespace

class HlsChunkCoreSource final : public ChunkSource {
public:
  HlsChunkCoreSource(std::vector<HlsChunkVariant> variants, AVDataSourceFactory factory,
      std::shared_ptr<HlsTimestampAdjusterProvider> adjusterProvider = nullptr,
      bool isLive = false)
      : variants_(std::move(variants)),
        factory_(std::move(factory)),
        adjusterProvider_(std::move(adjusterProvider)),
        isLive_(isLive) {
    for (const auto& variant : variants_) {
      chunksByVariant_.push_back(
          buildSegmentChunks(variant, variant.segments, {}, factory_, 0, adjusterProvider_));
    }
  }

  int64_t getAdjustedSeekPositionUs(const int64_t positionUs) override {
    std::lock_guard<std::mutex> lock(mutex_);
    int64_t selected = 0;
    const auto& chunks = chunksByVariant_[activeVariant_];
    for (const auto& chunk : chunks) {
      const auto media = std::dynamic_pointer_cast<MediaChunk>(chunk);
      if (media != nullptr && media->getStartTimeUs() <= positionUs) {
        selected = media->getStartTimeUs();
      }
    }
    return selected;
  }
  void maybeThrowError() override {}
  int getPreferredQueueSize(int64_t, const std::vector<std::shared_ptr<MediaChunk>>&) override {
    return static_cast<int>(getChunkCount());
  }
  bool shouldCancelLoad(int64_t, const std::shared_ptr<Chunk>&,
      const std::vector<std::shared_ptr<MediaChunk>>&) override {
    return false;
  }
  void getNextChunk(const LoadingInfo&, int64_t,
      const std::vector<std::shared_ptr<MediaChunk>>&, ChunkHolder& out) override {
    std::lock_guard<std::mutex> lock(mutex_);
    out.clear();
    if (activeVariant_ >= chunksByVariant_.size() ||
        nextIndex_ >= chunksByVariant_[activeVariant_].size()) {
      out.endOfStream = true;
      return;
    }
    out.chunk = chunksByVariant_[activeVariant_][nextIndex_++];
  }
  void onChunkLoadCompleted(const std::shared_ptr<Chunk>&) override {}
  bool onChunkLoadError(const std::shared_ptr<Chunk>&, bool,
      const LoadErrorHandlingPolicy::LoadErrorInfo&, LoadErrorHandlingPolicy&) override {
    return false;
  }
  void release() override {
    chunksByVariant_.clear();
    variants_.clear();
    nextIndex_ = 0;
    activeVariant_ = 0;
  }

  bool selectRepresentation(size_t index) override { return selectRepresentation(index, 0); }
  bool selectRepresentation(size_t index, int64_t positionUs) override {
    std::lock_guard<std::mutex> lock(mutex_);
    if (index >= chunksByVariant_.size()) {
      return false;
    }
    activeVariant_ = index;
    nextIndex_ = 0;
    if (positionUs > 0 && index < variants_.size()) {
      int64_t startUs = 0;
      for (size_t i = 0; i < variants_[index].segments.size(); ++i) {
        const auto& segment = variants_[index].segments[i];
        const int64_t segmentStartUs = segment.startTimeUs >= 0 ? segment.startTimeUs : startUs;
        if (segmentStartUs <= positionUs) {
          nextIndex_ = i;
        } else {
          break;
        }
        startUs = segmentStartUs + segment.durationUs;
      }
    }
    return true;
  }
  [[nodiscard]] bool isLive() const override { return isLive_; }
  [[nodiscard]] size_t getChunkCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return activeVariant_ < chunksByVariant_.size() ? chunksByVariant_[activeVariant_].size() : 0;
  }

  void appendSegments(size_t variantIndex, const std::vector<HlsSegment>& segments) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (variantIndex >= variants_.size() || segments.empty()) {
      return;
    }
    auto& variant = variants_[variantIndex];
    auto& chunks = chunksByVariant_[variantIndex];
    int64_t startUs = 0;
    for (const auto& segment : variant.segments) {
      startUs = (segment.startTimeUs >= 0 ? segment.startTimeUs : startUs) + segment.durationUs;
    }
    std::vector<HlsSegment> fresh;
    for (const auto& segment : segments) {
      const bool duplicate = std::any_of(variant.segments.begin(), variant.segments.end(),
          [&segment](const HlsSegment& existing) {
            return existing.uri == segment.uri ||
                (!segment.parts.empty() && !existing.parts.empty() &&
                    existing.parts.front().uri == segment.parts.front().uri);
          });
      if (!duplicate) {
        fresh.push_back(segment);
        variant.segments.push_back(segment);
      }
    }
    auto appended = buildSegmentChunks(variant, fresh, {}, factory_, startUs, adjusterProvider_);
    chunks.insert(chunks.end(), appended.begin(), appended.end());
  }
  [[nodiscard]] int64_t getLastSequence(size_t variantIndex) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return variantIndex < variants_.size() && !variants_[variantIndex].segments.empty()
        ? variants_[variantIndex].segments.back().sequence
        : -1;
  }
  [[nodiscard]] size_t getLastPartCount(size_t variantIndex) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return variantIndex < variants_.size() && !variants_[variantIndex].segments.empty()
        ? variants_[variantIndex].segments.back().parts.size()
        : 0;
  }
  [[nodiscard]] int64_t getDurationUs() const {
    std::lock_guard<std::mutex> lock(mutex_);
    int64_t durationUs = 0;
    for (const auto& variant : variants_) {
      int64_t startUs = 0;
      for (const auto& segment : variant.segments) {
        startUs = (segment.startTimeUs >= 0 ? segment.startTimeUs : startUs) + segment.durationUs;
      }
      durationUs = std::max(durationUs, startUs);
    }
    return durationUs;
  }

  bool selectPathway(const std::vector<std::string>& priority) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& pathway : priority) {
      for (size_t i = 0; i < variants_.size(); ++i) {
        if (variants_[i].pathwayId == pathway) {
          if (activeVariant_ != i) {
            activeVariant_ = i;
            nextIndex_ = 0;
          }
          return true;
        }
      }
    }
    return false;
  }

  [[nodiscard]] std::string getActivePathway() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return activeVariant_ < variants_.size() ? variants_[activeVariant_].pathwayId : std::string();
  }

private:
  std::vector<HlsChunkVariant> variants_;
  std::vector<std::vector<std::shared_ptr<Chunk>>> chunksByVariant_;
  AVDataSourceFactory factory_;
  std::shared_ptr<HlsTimestampAdjusterProvider> adjusterProvider_;
  bool isLive_ = false;
  mutable std::mutex mutex_;
  size_t activeVariant_ = 0;
  size_t nextIndex_ = 0;
};

HlsChunkCoreMediaSource::HlsChunkCoreMediaSource(std::shared_ptr<MediaItem> mediaItem,
    HlsPlaylist playlist,
    AVDataSourceFactory dataSourceFactory,
    MediaType mediaType,
    std::string refreshUrl)
    : HlsChunkCoreMediaSource(std::move(mediaItem), std::move(playlist),
          std::move(dataSourceFactory), mediaType, std::move(refreshUrl), nullptr, nullptr) {
}

HlsChunkCoreMediaSource::HlsChunkCoreMediaSource(std::shared_ptr<MediaItem> mediaItem,
    HlsPlaylist playlist,
    AVDataSourceFactory dataSourceFactory,
    MediaType mediaType,
    std::string refreshUrl,
    std::shared_ptr<DrmSessionManager> drmSessionManager,
    std::shared_ptr<DrmSessionManagerProvider> drmSessionManagerProvider)
    : mediaItem_(std::move(mediaItem)),
      dataSourceFactory_(std::move(dataSourceFactory)),
      isLive_(playlist.live),
      startOffsetUs_(playlist.startOffsetUs),
      drmSessionManager_(std::move(drmSessionManager)),
      drmSessionManagerProvider_(std::move(drmSessionManagerProvider)) {
  playlistUrl_ = refreshUrl.empty()
      ? (mediaItem_ != nullptr ? mediaItem_->getUrl() : std::string())
      : std::move(refreshUrl);
  targetDurationUs_ = std::max<int64_t>(1'000'000, playlist.targetDurationUs);
  steering_ = playlist.contentSteering;
  HlsChunkVariant variant;
  variant.segments = std::move(playlist.segments);
  variant.initializationUri = std::move(playlist.initializationUri);
  variant.initializationRangeStart = playlist.initializationRangeStart;
  variant.initializationRangeLength = playlist.initializationRangeLength;
  variant.mediaType = mediaType;
  variant.playlistUrl = playlistUrl_;
  variant.drmInitData = playlist.drmInitData;
  if (variant.drmInitData.isEmpty()) {
    for (const auto& segment : variant.segments) {
      if (!segment.drmInitData.isEmpty()) {
        variant.drmInitData = segment.drmInitData;
        break;
      }
    }
  }
  initialize({std::move(variant)});
}

HlsChunkCoreMediaSource::HlsChunkCoreMediaSource(std::shared_ptr<MediaItem> mediaItem,
    std::vector<HlsChunkVariant> variants,
    AVDataSourceFactory dataSourceFactory,
    bool isLive,
    int64_t startOffsetUs)
    : HlsChunkCoreMediaSource(std::move(mediaItem), std::move(variants),
          std::move(dataSourceFactory), isLive, startOffsetUs, nullptr, nullptr) {
}

HlsChunkCoreMediaSource::HlsChunkCoreMediaSource(std::shared_ptr<MediaItem> mediaItem,
    std::vector<HlsChunkVariant> variants,
    AVDataSourceFactory dataSourceFactory,
    bool isLive,
    int64_t startOffsetUs,
    std::shared_ptr<DrmSessionManager> drmSessionManager,
    std::shared_ptr<DrmSessionManagerProvider> drmSessionManagerProvider)
    : mediaItem_(std::move(mediaItem)),
      dataSourceFactory_(std::move(dataSourceFactory)),
      isLive_(isLive),
      startOffsetUs_(startOffsetUs),
      drmSessionManager_(std::move(drmSessionManager)),
      drmSessionManagerProvider_(std::move(drmSessionManagerProvider)) {
  initialize(std::move(variants));
}

HlsChunkCoreMediaSource::HlsChunkCoreMediaSource(std::shared_ptr<MediaItem> mediaItem,
    std::vector<HlsChunkGroup> groups,
    AVDataSourceFactory dataSourceFactory,
    const bool isLive,
    const int64_t startOffsetUs,
    const bool groupsTag,
    HlsContentSteering steering)
    : HlsChunkCoreMediaSource(std::move(mediaItem), std::move(groups),
          std::move(dataSourceFactory), isLive, startOffsetUs, groupsTag,
          std::move(steering), nullptr, nullptr) {
}

HlsChunkCoreMediaSource::HlsChunkCoreMediaSource(std::shared_ptr<MediaItem> mediaItem,
    std::vector<HlsChunkGroup> groups,
    AVDataSourceFactory dataSourceFactory,
    const bool isLive,
    const int64_t startOffsetUs,
    const bool,
    HlsContentSteering steering,
    std::shared_ptr<DrmSessionManager> drmSessionManager,
    std::shared_ptr<DrmSessionManagerProvider> drmSessionManagerProvider)
    : mediaItem_(std::move(mediaItem)),
      dataSourceFactory_(std::move(dataSourceFactory)),
      isLive_(isLive),
      startOffsetUs_(startOffsetUs),
      steering_(std::move(steering)),
      drmSessionManager_(std::move(drmSessionManager)),
      drmSessionManagerProvider_(std::move(drmSessionManagerProvider)) {
  initializeGroups(std::move(groups));
}

void HlsChunkCoreMediaSource::initialize(std::vector<HlsChunkVariant> variants) {
  HlsChunkGroup group;
  group.mediaType = variants.empty() ? MediaType::kMediaTypeVideo
                                     : variants.front().mediaType;
  group.variants = std::move(variants);
  initializeGroups({std::move(group)});
}

void HlsChunkCoreMediaSource::initializeGroups(std::vector<HlsChunkGroup> groups) {
  groups_ = std::move(groups);
  if (isLive_) {
    // HLS live playlists can expose a large backlog. The chunk period starts at the live edge, so
    // keep only the recent window instead of materializing the whole backlog as chunks.
    constexpr size_t kLiveWindowSegments = 6;
    for (auto& group : groups_) {
      for (auto& variant : group.variants) {
        if (variant.segments.size() > kLiveWindowSegments) {
          variant.segments.erase(variant.segments.begin(),
              variant.segments.end() - static_cast<std::ptrdiff_t>(kLiveWindowSegments));
        }
      }
    }
  }
  variants_.clear();
  sources_.clear();
  adjusterProvider_ = std::make_shared<HlsTimestampAdjusterProvider>();
  variantSourceIndex_.clear();
  variantSourceLocalIndex_.clear();
  for (const auto& group : groups_) {
    if (group.variants.empty()) {
      continue;
    }
    const size_t sourceIndex = sources_.size();
    sources_.push_back(std::make_shared<HlsChunkCoreSource>(
        group.variants, dataSourceFactory_, adjusterProvider_, isLive_));
    for (size_t i = 0; i < group.variants.size(); ++i) {
      variants_.push_back(group.variants[i]);
      variantSourceIndex_.push_back(sourceIndex);
      variantSourceLocalIndex_.push_back(i);
    }
  }
  variantPlaylistUrls_.clear();
  trackers_.clear();
  if (playlistUrl_.empty() && !variants_.empty()) {
    playlistUrl_ = variants_.front().playlistUrl;
  }
  for (const auto& variant : variants_) {
    variantPlaylistUrls_.push_back(variant.playlistUrl);
    trackers_.push_back(variant.playlistUrl.empty()
        ? nullptr
        : std::make_shared<HlsPlaylistTracker>(variant.playlistUrl,
              variant.redundantPlaylistUrls, dataSourceFactory_));
  }
  source_ = sources_.empty() ? nullptr : sources_.front();
  int64_t durationUs = 0;
  for (const auto& variant : variants_) {
    int64_t startUs = 0;
    for (const auto& segment : variant.segments) {
      startUs = (segment.startTimeUs >= 0 ? segment.startTimeUs : startUs) + segment.durationUs;
    }
    durationUs = std::max(durationUs, startUs);
  }
  const auto defaultStart = [this](const int64_t duration) {
    const int64_t fromStart = startOffsetUs_ >= 0 ? startOffsetUs_ : duration + startOffsetUs_;
    return std::clamp<int64_t>(fromStart, 0, duration);
  };
  if (isLive_) {
    const int64_t targetDurationUs = !variants_.empty() && !variants_.front().segments.empty()
        ? std::max<int64_t>(1'000'000, variants_.front().segments.back().durationUs)
        : 2'000'000;
    const int64_t windowDurationUs = durationUs + targetDurationUs * 2;
    const int64_t liveStart = 0;
    timeline_ = std::make_shared<SinglePeriodTimeline>(windowDurationUs, windowDurationUs, 0,
        liveStart, false, true, true, mediaItem_);
  } else {
    timeline_ = std::make_shared<SinglePeriodTimeline>(durationUs, durationUs, 0,
        defaultStart(durationUs), true, false, false, mediaItem_);
  }
}

HlsChunkCoreMediaSource::~HlsChunkCoreMediaSource() {
  steeringStop_ = true;
  if (steeringThread_.joinable()) {
    steeringThread_.join();
  }
  refreshStop_ = true;
  if (refreshThread_.joinable()) {
    refreshThread_.join();
  }
}

void HlsChunkCoreMediaSource::prepareSourceInternal() {
  if (timeline_ != nullptr) {
    refreshSourceInfo(timeline_);
  }
  if (!steering_.serverUri.empty() && !steeringThread_.joinable()) {
    steeringStop_ = false;
    steeringThread_ = std::thread([this] {
      HlsContentSteeringClient client(dataSourceFactory_);
      while (!steeringStop_) {
        const auto manifest = client.fetch(steering_.serverUri, steering_.pathwayId);
        if (manifest.has_value() && !manifest->pathwayPriority.empty()) {
          setPathwayPriority(manifest->pathwayPriority);
        }
        const int ttlSeconds = manifest.has_value() && manifest->ttlSeconds > 0
            ? manifest->ttlSeconds
            : 5;
        for (int elapsed = 0; elapsed < ttlSeconds * 10 && !steeringStop_; ++elapsed) {
          std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
      }
    });
  }
  if (isLive_ && !playlistUrl_.empty() && !refreshThread_.joinable()) {
    refreshStop_ = false;
    refreshThread_ = std::thread([this] {
      std::vector<int64_t> lastSequences(variantPlaylistUrls_.size(), -1);
      std::vector<size_t> lastParts(variantPlaylistUrls_.size(), 0);
      std::vector<bool> canBlock(variantPlaylistUrls_.size(), false);
      std::vector<bool> canSkip(variantPlaylistUrls_.size(), false);
      std::vector<bool> lowLatency(variantPlaylistUrls_.size(), false);
      while (!refreshStop_) {
        bool appended = false;
        if (!variantPlaylistUrls_.empty()) {
          for (size_t i = 0; i < variantPlaylistUrls_.size(); ++i) {
            if (variantPlaylistUrls_[i].empty()) {
              continue;
            }
            if (i >= trackers_.size() || trackers_[i] == nullptr) {
              continue;
            }
            const auto& tracker = trackers_[i];
            HlsPlaylist playlist;
            if (canBlock[i] && lastSequences[i] >= 0 &&
                variantPlaylistUrls_[i].rfind("http", 0) == 0) {
              playlist = tracker->loadBlocking(lastSequences[i] + 1, lastParts[i], 5000,
                  canSkip[i], lowLatency[i] ? "v2" : "YES");
            } else {
              playlist = tracker->load();
            }
            if (i >= variantSourceIndex_.size() ||
                variantSourceIndex_[i] >= sources_.size()) {
              continue;
            }
            const auto& source = sources_[variantSourceIndex_[i]];
            const size_t localIndex = variantSourceLocalIndex_[i];
            if (!playlist.segments.empty()) {
              std::vector<HlsSegment> freshSegments = playlist.segments;
              constexpr size_t kLiveWindowSegments = 8;
              if (freshSegments.size() > kLiveWindowSegments) {
                freshSegments.erase(freshSegments.begin(),
                    freshSegments.end() - static_cast<std::ptrdiff_t>(kLiveWindowSegments));
              }
              source->appendSegments(localIndex, freshSegments);
              appended = true;
            }
            if (!playlist.segments.empty()) {
              lastSequences[i] = source->getLastSequence(localIndex);
              lastParts[i] = source->getLastPartCount(localIndex);
              canBlock[i] = playlist.canBlockReload;
              canSkip[i] = playlist.canSkipUntilUs > 0;
              lowLatency[i] = playlist.partTargetDurationUs > 0;
            }
          }
        } else if (!playlistUrl_.empty() && source_ != nullptr) {
          HlsPlaylistTracker tracker(playlistUrl_, dataSourceFactory_);
          const HlsPlaylist playlist = tracker.load();
          if (!playlist.segments.empty()) {
            source_->appendSegments(0, playlist.segments);
            appended = true;
          }
        }
        if (appended && !sources_.empty()) {
          int64_t durationUs = 0;
          for (const auto& source : sources_) {
            durationUs = std::max(durationUs, source->getDurationUs());
          }
          // Note: publishing a new timeline on every append makes the player rebuild the period (and
          // the decoder). A dedupe that published only when the live window moved was tried and made
          // live playback slower without reducing the rebuilds, so the original refresh schedule is
          // kept; see COMMERCIAL_GAP 8.10 for the measurement.
          const int64_t windowDurationUs = durationUs + targetDurationUs_ * 2;
          auto updated = std::make_shared<SinglePeriodTimeline>(windowDurationUs,
              windowDurationUs, 0, std::max<int64_t>(0, durationUs - targetDurationUs_), false,
              true, true, mediaItem_);
          timeline_ = updated;
          refreshSourceInfo(updated);
        }
        std::this_thread::sleep_for(
            std::chrono::milliseconds(std::max<int64_t>(500, targetDurationUs_ / 2000)));
      }
    });
  }
}

void HlsChunkCoreMediaSource::releaseSourceInternal() {
  steeringStop_ = true;
  if (steeringThread_.joinable()) {
    steeringThread_.join();
  }
  refreshStop_ = true;
  if (refreshThread_.joinable()) {
    refreshThread_.join();
  }
  for (const auto& period : periods_) {
    period->release();
  }
  periods_.clear();
  sources_.clear();
  variantSourceIndex_.clear();
  variantSourceLocalIndex_.clear();
  trackers_.clear();
  source_.reset();
}

bool HlsChunkCoreMediaSource::setPathwayPriority(const std::vector<std::string>& priority) {
  bool selected = false;
  for (const auto& source : sources_) {
    selected = source->selectPathway(priority) || selected;
  }
  return selected;
}

std::string HlsChunkCoreMediaSource::getActivePathway() const {
  return !sources_.empty() ? sources_.front()->getActivePathway() : std::string();
}

std::shared_ptr<MediaPeriod> HlsChunkCoreMediaSource::createPeriod(MediaPeriodId id,
    const std::shared_ptr<Allocator>& allocator,
    const int64_t startPositionUs) {
  static_cast<void>(id);
  static_cast<void>(startPositionUs);
  const auto resolveDrm = [this](const DrmInitData& initData) {
    return drmSessionManagerProvider_ != nullptr
        ? drmSessionManagerProvider_->get(initData)
        : drmSessionManager_;
  };
  if (groups_.size() > 1) {
    std::vector<ChunkMediaStream> streams;
    streams.reserve(groups_.size());
    for (size_t groupIndex = 0; groupIndex < groups_.size(); ++groupIndex) {
      const auto& group = groups_[groupIndex];
      if (group.variants.empty() || groupIndex >= sources_.size()) {
        continue;
      }
      std::vector<std::shared_ptr<MediaFormat>> formats;
      formats.reserve(group.variants.size());
      for (const auto& variant : group.variants) {
        auto format = group.mediaType == MediaType::kMediaTypeVideo
            ? MediaFormat::CreateVideoFormat("video/mp4", variant.width, variant.height)
            : MediaFormat::CreateAudioFormat("audio/mp4", 0, 0);
        format->setCodecs(variant.codecs);
        format->setLanguage(variant.language);
        format->setAverageBitrate(variant.bandwidth);
        formats.push_back(std::move(format));
      }
      ChunkMediaStream stream;
      stream.mediaType = group.mediaType;
      stream.chunkSource = sources_[groupIndex];
      stream.trackGroup = std::make_shared<TrackGroup>(group.mediaType, formats);
      stream.drmSessionManager = resolveDrm(group.variants.front().drmInitData);
      stream.drmInitData = group.variants.front().drmInitData;
      streams.push_back(std::move(stream));
    }
    if (!streams.empty()) {
      auto period = std::make_shared<MultiStreamChunkMediaPeriod>(std::move(streams), allocator);
      periods_.push_back(period);
      return period;
    }
  }
  const MediaType mediaType = variants_.empty() ? MediaType::kMediaTypeVideo
                                                : variants_.front().mediaType;
  std::vector<std::shared_ptr<MediaFormat>> formats;
  for (const auto& variant : variants_) {
    auto format = variant.mediaType == MediaType::kMediaTypeVideo
        ? MediaFormat::CreateVideoFormat("video/mp4", variant.width, variant.height)
        : MediaFormat::CreateAudioFormat("audio/mp4", 0, 0);
    format->setCodecs(variant.codecs);
    format->setLanguage(variant.language);
    format->setAverageBitrate(variant.bandwidth);
    formats.push_back(std::move(format));
  }
  auto group = std::make_shared<TrackGroup>(mediaType, formats);
  if (source_ != nullptr) {
    source_->selectRepresentation(0, startPositionUs);
  }
  const DrmInitData drmInitData = variants_.empty() ? DrmInitData{} : variants_.front().drmInitData;
  auto period = std::make_shared<ChunkMediaPeriod>(source_, mediaType, allocator, group,
      resolveDrm(drmInitData), drmInitData);
  periods_.push_back(period);
  return period;
}

void HlsChunkCoreMediaSource::releasePeriod(const std::shared_ptr<MediaPeriod>& period) {
  if (period != nullptr) {
    period->release();
  }
  periods_.erase(std::remove(periods_.begin(), periods_.end(), period), periods_.end());
}

} // namespace coral
