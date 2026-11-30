#include <coral/source/hls/HlsMediaSourceFactory.h>

#include <coral/source/hls/HlsContentSteeringClient.h>
#include <coral/source/hls/HlsPlaylist.h>

#include "HlsChunkCoreMediaSource.h"
#include "HlsVariantGrouping.h"
#include "../DeferredMediaSource.h"

#include <coral/source/MergingMediaSource.h>

#include <algorithm>
#include <cstdio>
#include <atomic>
#include <cstdlib>
#include <memory>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

namespace coral {
namespace {

bool chunkCoreEnabled() {
  const char* value = std::getenv("CORAL_USE_CHUNK_CORE");
  return value == nullptr || std::string(value) != "0";
}

std::vector<uint8_t> readAll(const std::string& url, const AVDataSourceFactory& factory) {
  auto dataSource = factory(url);
  if (dataSource == nullptr || !dataSource->open(url)) {
    return {};
  }
  std::vector<uint8_t> data;
  std::vector<uint8_t> chunk(64U * 1024U);
  long position = 0;
  while (true) {
    const int read = dataSource->readAt(position, chunk.data(), 0, chunk.size());
    if (read <= 0) {
      break;
    }
    data.insert(data.end(), chunk.begin(), chunk.begin() + read);
    position += read;
  }
  dataSource->close();
  return data;
}

std::shared_ptr<MediaSource> createSegmentedSource(const std::shared_ptr<MediaItem>& mediaItem,
    const std::string& playlistUrl,
    const AVDataSourceFactory& factory,
    const std::shared_ptr<DrmSessionManager>& drmSessionManager,
    const std::shared_ptr<DrmSessionManagerProvider>& drmSessionManagerProvider,
    std::string language = {},
    MediaType mediaType = MediaType::kMediaTypeVideo) {
  const std::vector<uint8_t> data = readAll(playlistUrl, factory);
  if (data.empty()) {
    return nullptr;
  }
  const HlsPlaylist playlist =
      HlsPlaylistParser::parse(playlistUrl, std::string(data.begin(), data.end()));
  if (playlist.master || playlist.segments.empty()) {
    return nullptr;
  }
  bool aesSupported = true;
  for (const auto& segment : playlist.segments) {
    if (!segment.key.method.empty() && segment.key.method != "AES-128") {
      aesSupported = false;
      break;
    }
  }
  bool chunkCompatible = true;
  for (const auto& segment : playlist.segments) {
    if (segment.initializationUri.empty() && segment.uri.find(".m4s") == std::string::npos &&
        segment.uri.find(".mp4") == std::string::npos &&
            segment.uri.find(".ts") == std::string::npos) {
      chunkCompatible = false;
      break;
    }
  }
  if (chunkCoreEnabled() && aesSupported && chunkCompatible) {
    return std::make_shared<HlsChunkCoreMediaSource>(
        mediaItem, playlist, factory, mediaType, playlistUrl, drmSessionManager,
        drmSessionManagerProvider);
  }
  return nullptr;
}

bool readVariant(const std::string& playlistUrl,
    const AVDataSourceFactory& factory,
    const HlsVariant& metadata,
    const HlsKey& sessionKey,
    const std::map<std::string, std::string>& variables,
    SegmentVariant& variant) {
  const std::vector<uint8_t> data = readAll(playlistUrl, factory);
  if (data.empty()) {
    return false;
  }
  const HlsPlaylist playlist =
      HlsPlaylistParser::parse(playlistUrl, std::string(data.begin(), data.end()), variables);
  if (playlist.master || playlist.segments.empty()) {
    return false;
  }
  variant.segments = playlist.segments;
  if (!sessionKey.method.empty() && sessionKey.method != "NONE") {
    for (auto& segment : variant.segments) {
      if (segment.key.method.empty()) {
        segment.key = sessionKey;
      }
    }
  }
  variant.preloadHint = playlist.preloadHint;
  variant.initializationUri = playlist.initializationUri;
  variant.initializationRangeStart = playlist.initializationRangeStart;
  variant.initializationRangeLength = playlist.initializationRangeLength;
  variant.bandwidth = metadata.bandwidth;
  variant.mediaType = metadata.width > 0 || metadata.height > 0
      ? MediaType::kMediaTypeVideo
      : MediaType::kMediaTypeAudio;
  variant.width = metadata.width;
  variant.height = metadata.height;
  variant.codecs = metadata.codecs;
  variant.drmInitData = playlist.drmInitData;
  variant.live = playlist.live;
  variant.targetDurationUs = playlist.targetDurationUs;
  variant.playlistUrl = playlistUrl;
  variant.pathwayId = metadata.pathwayId;
  return true;
}

} // namespace

HlsMediaSourceFactory::HlsMediaSourceFactory(AVDataSourceFactory dataSourceFactory,
    const int64_t preferredBandwidth,
    std::shared_ptr<DrmSessionManager> drmSessionManager) noexcept
    : dataSourceFactory(std::move(dataSourceFactory)),
      preferredBandwidth(preferredBandwidth),
      drmSessionManager(std::move(drmSessionManager)) {
}

std::shared_ptr<MediaSource>
HlsMediaSourceFactory::createMediaSource(const std::shared_ptr<MediaItem>& mediaItem) {
  if (mediaItem == nullptr) {
    return nullptr;
  }
  const AVDataSourceFactory configuredFactory = dataSourceFactory;
  const int64_t bandwidth = preferredBandwidth;
  const auto drm = drmSessionManager;
  const auto provider = drmSessionManagerProvider;
  auto build = [mediaItem, configuredFactory, bandwidth, drm, provider]() -> std::shared_ptr<MediaSource> {
    const AVDataSourceFactory factory =
        configuredFactory != nullptr ? configuredFactory : createDefaultDataSourceFactory();
    const std::vector<uint8_t> data = readAll(mediaItem->getUrl(), factory);
    if (data.empty()) {
      return nullptr;
    }
    const HlsPlaylist playlist =
        HlsPlaylistParser::parse(mediaItem->getUrl(), std::string(data.begin(), data.end()));
    if (!playlist.master) {
      if (!playlist.drmInitData.isEmpty()) {
        return nullptr;
      }
      bool chunkCoreDrmSupported = true;
      for (const auto& segment : playlist.segments) {
        if (!segment.key.method.empty() && segment.key.method != "AES-128") {
          chunkCoreDrmSupported = false;
          break;
        }
      }
      bool chunkCompatible = true;
      for (const auto& segment : playlist.segments) {
        if (segment.initializationUri.empty() &&
            segment.uri.find(".m4s") == std::string::npos &&
            segment.uri.find(".mp4") == std::string::npos &&
            segment.uri.find(".ts") == std::string::npos) {
          chunkCompatible = false;
          break;
        }
      }
      if (chunkCoreEnabled() &&
          !playlist.segments.empty() && chunkCoreDrmSupported && chunkCompatible) {
        return std::make_shared<HlsChunkCoreMediaSource>(mediaItem, playlist, factory);
      }
      if (auto source = createSegmentedSource(mediaItem, mediaItem->getUrl(), factory, drm, provider);
          source != nullptr) {
        return source;
      }
      return nullptr;
    }

    // Every variant has its own media playlist. Reading them one at a time adds one network round
    // trip per rendition and is the dominant startup cost of a large master playlist (the ExoPlayer
    // test master has 24 variants). Fetch a bounded number concurrently, then keep manifest order.
    std::vector<const HlsVariant*> candidates;
    for (const auto& variant : playlist.variants) {
      if (variant.uri.empty()) {
        continue;
      }
      if (variant.width == 0 && variant.height == 0 &&
          variant.codecs.find("avc1") == std::string::npos &&
          variant.codecs.find("hvc1") == std::string::npos &&
          variant.codecs.find("hev1") == std::string::npos &&
          variant.codecs.find("av01") == std::string::npos &&
          variant.codecs.find("vp09") == std::string::npos) {
        continue;
      }
      candidates.push_back(&variant);
    }
    if (std::getenv("CORAL_HLS_STEERING") != nullptr && playlist.hasContentSteering) {
      HlsContentSteeringClient client(factory);
      const auto steering = client.fetch(
          playlist.contentSteering.serverUri, playlist.contentSteering.pathwayId);
      if (steering.has_value() && !steering->pathwayPriority.empty()) {
        // Keep the fallback pathways in the list: prioritizing them is enough for the initial
        // selection, and a preferred-pathway failure must not fall back to whole-file playback.
        const auto& priority = steering->pathwayPriority;
        std::stable_sort(candidates.begin(), candidates.end(),
            [&priority](const HlsVariant* left, const HlsVariant* right) {
              const auto rank = [&priority](const HlsVariant* variant) {
                const auto found = std::find(priority.begin(), priority.end(), variant->pathwayId);
                return found == priority.end()
                    ? priority.size()
                    : static_cast<size_t>(std::distance(priority.begin(), found));
              };
              return rank(left) < rank(right);
            });
      }
    }
    const HlsKey sessionKey =
        playlist.sessionKeys.empty() ? HlsKey{} : playlist.sessionKeys.front();
    // Media playlists only see the master variables they explicitly IMPORT. ExoPlayer does not
    // leak all master EXT-X-DEFINE values into every rendition.
    std::map<std::string, std::string> mediaVariables;
    for (const auto& name : playlist.importedVariables) {
      const auto found = playlist.variables.find(name);
      if (found != playlist.variables.end()) {
        mediaVariables[name] = found->second;
      }
    }
    std::vector<std::optional<SegmentVariant>> parsedVariants(candidates.size());
    std::atomic<size_t> nextVariant{0};
    const size_t workerCount = std::min<size_t>(8, candidates.size());
    std::vector<std::thread> workers;
    workers.reserve(workerCount);
    for (size_t worker = 0; worker < workerCount; ++worker) {
      workers.emplace_back([&] {
        while (true) {
          const size_t index = nextVariant.fetch_add(1, std::memory_order_relaxed);
          if (index >= candidates.size()) {
            return;
          }
          SegmentVariant parsed;
          if (readVariant(candidates[index]->uri, factory, *candidates[index], sessionKey,
                  mediaVariables, parsed)) {
            parsedVariants[index] = std::move(parsed);
          }
        }
      });
    }
    for (auto& worker : workers) {
      worker.join();
    }
    std::vector<SegmentVariant> variants;
    variants.reserve(parsedVariants.size());
    for (auto& parsed : parsedVariants) {
      if (parsed.has_value()) {
        variants.push_back(std::move(*parsed));
      }
    }
    if (!playlist.hasContentSteering) {
      variants = mergeContentSteeringPathways(std::move(variants));
    }
    if (variants.empty() && std::getenv("CORAL_HLS_IFRAME") != nullptr &&
        !playlist.iFrameVariants.empty()) {
      const auto& iframe = playlist.iFrameVariants.front();
      const auto iframeData = readAll(iframe.uri, factory);
      if (!iframeData.empty()) {
        const HlsPlaylist iframePlaylist = HlsPlaylistParser::parse(
            iframe.uri, std::string(iframeData.begin(), iframeData.end()), mediaVariables);
        if (!iframePlaylist.segments.empty()) {
          SegmentVariant trickPlay;
          trickPlay.segments = iframePlaylist.segments;
          trickPlay.initializationUri = iframePlaylist.initializationUri;
          trickPlay.initializationRangeStart = iframePlaylist.initializationRangeStart;
          trickPlay.initializationRangeLength = iframePlaylist.initializationRangeLength;
          trickPlay.bandwidth = iframe.bandwidth;
          trickPlay.mediaType = MediaType::kMediaTypeVideo;
          trickPlay.width = iframe.width;
          trickPlay.height = iframe.height;
          trickPlay.codecs = iframe.codecs;
          trickPlay.live = iframePlaylist.live;
          trickPlay.targetDurationUs = iframePlaylist.targetDurationUs;
          trickPlay.playlistUrl = iframe.uri;
          variants.push_back(std::move(trickPlay));
        }
      }
    }
    if (variants.empty()) {
      return nullptr;
    }
    std::string audioGroup;
    std::string subtitleGroup;
    for (const auto& variant : playlist.variants) {
      if (!variant.audioGroupId.empty() && audioGroup.empty()) {
        audioGroup = variant.audioGroupId;
      }
      if (!variant.subtitleGroupId.empty() && subtitleGroup.empty()) {
        subtitleGroup = variant.subtitleGroupId;
      }
    }
    bool hasLiveVariant = false;
    for (const auto& variant : variants) {
      hasLiveVariant = hasLiveVariant || variant.live;
    }
    bool chunkCompatible = !variants.empty();
    for (const auto& variant : variants) {
      if (!variant.initializationData.empty() || !variant.initializationUri.empty()) {
        continue;
      }
      for (const auto& segment : variant.segments) {
        if (segment.uri.find(".m4s") == std::string::npos &&
            segment.uri.find(".mp4") == std::string::npos &&
            segment.uri.find(".ts") == std::string::npos) {
          chunkCompatible = false;
          break;
        }
      }
      if (!chunkCompatible) break;
    }
    for (const auto& variant : variants) {
      if (!variant.drmInitData.isEmpty()) {
        return nullptr;
      }
    }
    std::shared_ptr<MediaSource> videoSource;
    if (chunkCoreEnabled() && chunkCompatible) {
      std::vector<HlsChunkVariant> chunkVariants;
      chunkVariants.reserve(variants.size());
      for (auto& variant : variants) {
        HlsChunkVariant chunkVariant;
        chunkVariant.segments = std::move(variant.segments);
        chunkVariant.initializationData = std::move(variant.initializationData);
        chunkVariant.initializationUri = std::move(variant.initializationUri);
        chunkVariant.initializationRangeStart = variant.initializationRangeStart;
        chunkVariant.initializationRangeLength = variant.initializationRangeLength;
        chunkVariant.mediaType = variant.mediaType;
        chunkVariant.bandwidth = variant.bandwidth;
        chunkVariant.width = variant.width;
        chunkVariant.height = variant.height;
        chunkVariant.codecs = std::move(variant.codecs);
        chunkVariant.language = std::move(variant.language);
        chunkVariant.playlistUrl = std::move(variant.playlistUrl);
        chunkVariant.pathwayId = std::move(variant.pathwayId);
        chunkVariant.redundantPlaylistUrls = std::move(variant.redundantPlaylistUrls);
        chunkVariant.drmInitData = variant.drmInitData;
        chunkVariants.push_back(std::move(chunkVariant));
      }
      videoSource = std::make_shared<HlsChunkCoreMediaSource>(
          mediaItem, std::move(chunkVariants), factory, hasLiveVariant, playlist.startOffsetUs,
          drm, provider);
      if (audioGroup.empty() && subtitleGroup.empty()) {
        return videoSource;
      }
    } else {
      return nullptr;
    }

    std::vector<std::shared_ptr<MediaSource>> sources;
    sources.push_back(videoSource);

    for (const auto& variant : playlist.variants) {
      if (!variant.audioGroupId.empty() && audioGroup.empty()) {
        audioGroup = variant.audioGroupId;
      }
      if (!variant.subtitleGroupId.empty() && subtitleGroup.empty()) {
        subtitleGroup = variant.subtitleGroupId;
      }
    }
    if (!audioGroup.empty()) {
      for (const auto& rendition : playlist.renditions) {
        if (rendition.type != "AUDIO" || rendition.groupId != audioGroup ||
            rendition.uri.empty()) {
          continue;
        }
        if (auto audioSource = createSegmentedSource(mediaItem, rendition.uri, factory, drm, provider,
                rendition.language, MediaType::kMediaTypeAudio);
            audioSource != nullptr) {
          sources.push_back(std::move(audioSource));
        }
      }
    }
    if (!subtitleGroup.empty()) {
      for (const auto& rendition : playlist.renditions) {
        if (rendition.type != "SUBTITLES" || rendition.groupId != subtitleGroup ||
            rendition.uri.empty()) {
          continue;
        }
        if (auto subtitleSource = createSegmentedSource(mediaItem, rendition.uri, factory, drm, provider,
                rendition.language, MediaType::kMediaTypeSubtitle);
            subtitleSource != nullptr) {
          sources.push_back(std::move(subtitleSource));
        }
      }
    }
    if (sources.size() == 1) {
      return videoSource;
    }
    if (sources.size() > 1) {
      std::vector<HlsChunkGroup> chunkGroups;
      bool allChunkCore = true;
      for (const auto& source : sources) {
        auto chunkSource = std::dynamic_pointer_cast<HlsChunkCoreMediaSource>(source);
        if (chunkSource == nullptr || chunkSource->getVariants().empty()) {
          allChunkCore = false;
          break;
        }
        HlsChunkGroup group;
        group.variants = chunkSource->getVariants();
        group.mediaType = group.variants.front().mediaType;
        group.language = group.variants.front().language;
        chunkGroups.push_back(std::move(group));
      }
      if (allChunkCore) {
        return std::make_shared<HlsChunkCoreMediaSource>(mediaItem, std::move(chunkGroups),
            factory, hasLiveVariant, playlist.startOffsetUs, true,
            playlist.contentSteering);
      }
    }
    return std::make_shared<MergingMediaSource>(std::move(sources));
  };
  return std::make_shared<DeferredMediaSource>(mediaItem, std::move(build), "HLS");
}

} // namespace coral
