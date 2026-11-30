#include <coral/source/dash/DashMediaSourceFactory.h>

#include <coral/source/dash/DashManifest.h>
#include <coral/source/dash/DashMediaSource.h>

#include <coral/source/MergingMediaSource.h>
#include <coral/source/ProgressiveMediaSource.h>

#include "DashDataSource.h"
#include "DashLiveMediaSource.h"
#include "DashMultiPeriodMediaSource.h"
#include <coral/drm/DrmKeySystem.h>
#include "DashPeriodMediaSource.h"
#include "../DeferredMediaSource.h"

#include <map>
#include <memory>
#include <minilog/log.h>
#include <thread>
#include <utility>
#include <vector>

namespace coral {
namespace {
namespace {

uint32_t readUInt32(const std::vector<uint8_t>& data, size_t offset) {
  return (static_cast<uint32_t>(data[offset]) << 24) |
         (static_cast<uint32_t>(data[offset + 1]) << 16) |
         (static_cast<uint32_t>(data[offset + 2]) << 8) |
         static_cast<uint32_t>(data[offset + 3]);
}

uint64_t readUInt64(const std::vector<uint8_t>& data, size_t offset) {
  return (static_cast<uint64_t>(readUInt32(data, offset)) << 32) |
         readUInt32(data, offset + 4);
}

struct SidxSegment {
  int64_t start = 0;
  int64_t length = 0;
  int64_t durationUs = 0;
  int64_t startTimeUs = 0;
};

std::vector<SidxSegment> parseSidx(const std::vector<uint8_t>& data, const int64_t base,
    const int64_t indexLength, const int64_t presentationTimeOffsetUs) {
  std::vector<SidxSegment> segments;
  if (data.size() < 32 || readUInt32(data, 4) != 0x73696478) {
    return segments;
  }
  const size_t boxSize = readUInt32(data, 0);
  if (boxSize > data.size() || boxSize < 32) {
    return segments;
  }
  const uint32_t version = readUInt32(data, 8) >> 24;
  const uint32_t timescale = readUInt32(data, 16);
  const int64_t earliestTicks = version == 1 ? static_cast<int64_t>(readUInt64(data, 20))
                                             : static_cast<int64_t>(readUInt32(data, 20));
  int64_t startTimeUs = timescale > 0
      ? earliestTicks * 1'000'000 / timescale - presentationTimeOffsetUs
      : 0;
  size_t offset = 20;
  if (version == 1) {
    offset += 8;
  } else {
    offset += 4;
  }
  uint64_t firstOffset = 0;
  if (version == 1) {
    firstOffset = readUInt64(data, offset);
    offset += 8;
  } else {
    firstOffset = readUInt32(data, offset);
    offset += 4;
  }
  offset += 2;
  const uint16_t referenceCount = static_cast<uint16_t>((data[offset] << 8) | data[offset + 1]);
  offset += 2;
  int64_t mediaStart = base + static_cast<int64_t>(boxSize) + static_cast<int64_t>(firstOffset);
  for (uint16_t i = 0; i < referenceCount && offset + 12 <= data.size(); ++i) {
    const uint32_t reference = readUInt32(data, offset);
    const uint32_t duration = readUInt32(data, offset + 4);
    offset += 12;
    if ((reference & 0x80000000u) != 0) {
      continue;
    }
    SidxSegment segment;
    segment.start = mediaStart;
    segment.length = reference & 0x7FFFFFFFu;
    segment.durationUs = timescale > 0
        ? static_cast<int64_t>(duration) * 1'000'000 / timescale
        : 1'000'000;
    segment.startTimeUs = startTimeUs;
    startTimeUs += segment.durationUs;
    mediaStart += segment.length;
    if (segment.length > 0) {
      segments.push_back(segment);
    }
  }
  return segments;
}

} // namespace

namespace {

} // namespace
std::vector<uint8_t> readManifest(const std::string& url, const AVDataSourceFactory& factory) {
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

} // namespace

DashMediaSourceFactory::DashMediaSourceFactory(AVDataSourceFactory dataSourceFactory,
    const int64_t preferredBandwidth,
    std::shared_ptr<DrmSessionManager> drmSessionManager) noexcept
    : dataSourceFactory(std::move(dataSourceFactory)),
      preferredBandwidth(preferredBandwidth),
      drmSessionManager(std::move(drmSessionManager)) {
}

std::shared_ptr<MediaSource>
DashMediaSourceFactory::createMediaSource(const std::shared_ptr<MediaItem>& mediaItem) {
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
    const std::vector<uint8_t> data = readManifest(mediaItem->getUrl(), factory);
    if (data.empty()) {
      return std::make_shared<DashMediaSource>(mediaItem, factory, bandwidth);
    }
    DashManifest manifest =
        DashManifestParser::parse(mediaItem->getUrl(), std::string(data.begin(), data.end()));
    for (const auto& representation : manifest.representations) {
      if (representation.drmInitData.isEmpty()) {
        continue;
      }
      if (findDrmScheme(representation.drmInitData, DrmKeySystem::kClearKey) == nullptr) {
        return nullptr;
      }
    }
    if (manifest.dynamic && manifest.minimumUpdatePeriodUs > 0) {
      return std::make_shared<DashLiveMediaSource>(
          mediaItem, mediaItem->getUrl(), factory, drm);
    }
    // A SegmentBase representation has its own sidx. Reading them one by one serializes one network
    // round trip per representation; on a high-latency link that dominates startup. They are
    // independent, so fetch them concurrently and apply the results in manifest order afterwards.
    std::vector<std::vector<SidxSegment>> sidxByRepresentation(manifest.representations.size());
    std::vector<std::thread> indexThreads;
    indexThreads.reserve(manifest.representations.size());
    for (size_t index = 0; index < manifest.representations.size(); ++index) {
      auto* representation = &manifest.representations[index];
      auto* sidxOut = &sidxByRepresentation[index];
      if (representation->indexRangeLength <= 0 || representation->singleFileUrl.empty()) {
        continue;
      }
      indexThreads.emplace_back([&factory, representation, sidxOut] {
        auto indexSource = factory(representation->singleFileUrl);
        if (indexSource == nullptr || !indexSource->open(representation->singleFileUrl)) {
          return;
        }
        std::vector<uint8_t> index(static_cast<size_t>(representation->indexRangeLength));
        long position = 0;
        while (position < static_cast<long>(index.size())) {
          const int read = indexSource->readAt(
              static_cast<long>(representation->indexRangeStart) + position, index.data(),
              static_cast<size_t>(position), index.size() - static_cast<size_t>(position));
          if (read <= 0) {
            break;
          }
          position += read;
        }
        indexSource->close();
        *sidxOut = parseSidx(index, representation->indexRangeStart,
            representation->indexRangeLength, representation->presentationTimeOffsetUs);
      });
    }
    for (auto& thread : indexThreads) {
      thread.join();
    }
    for (size_t index = 0; index < manifest.representations.size(); ++index) {
      auto& representation = manifest.representations[index];
      if (representation.indexRangeLength <= 0 || representation.singleFileUrl.empty()) {
        continue;
      }
      const auto& sidx = sidxByRepresentation[index];
      if (sidx.empty()) {
        // The MPD advertised an index that is not a usable sidx (or points at another box). Treat
        // the resource as a single whole-file segment; carrying the advertised initialization range
        // would read the moov twice.
        representation.initializationUrl.clear();
        representation.initializationRangeStart = -1;
        representation.initializationRangeLength = -1;
        continue;
      }
      representation.segmentUrls.clear();
      representation.segmentDurationsUs.clear();
      representation.segmentRangeStarts.clear();
      representation.segmentRangeLengths.clear();
      representation.segmentStartTimesUs.clear();
      for (const auto& segment : sidx) {
        representation.segmentUrls.push_back(representation.singleFileUrl);
        representation.segmentDurationsUs.push_back(segment.durationUs);
        representation.segmentRangeStarts.push_back(segment.start);
        representation.segmentRangeLengths.push_back(segment.length);
        representation.segmentStartTimesUs.push_back(segment.startTimeUs);
      }
      representation.segmentCount = static_cast<int64_t>(sidx.size());
    }
    std::map<int64_t, std::vector<DashRepresentation>> periodGroups;
    for (const auto& representation : manifest.representations) {
      periodGroups[representation.periodStartUs].push_back(representation);
    }
    if (manifest.periods.size() > 1) {
      std::vector<std::shared_ptr<MediaSource>> periods;
      for (const auto& period : manifest.periods) {
        std::vector<std::vector<DashRepresentation>> adaptationGroups;
        for (const auto& adaptation : period.adaptationSets) {
          std::vector<DashRepresentation> representations;
          for (const auto& representation : adaptation.representations) {
            if (!representation.segmentUrls.empty()) {
              representations.push_back(representation);
            }
          }
          if (!representations.empty()) {
            adaptationGroups.push_back(std::move(representations));
          }
        }
        if (!adaptationGroups.empty()) {
          periods.push_back(std::make_shared<DashPeriodMediaSource>(mediaItem,
              std::move(adaptationGroups), factory, drm, manifest.dynamic, manifest.events,
              true, provider));
        }
      }
      if (!periods.empty()) {
        return std::make_shared<DashMultiPeriodMediaSource>(mediaItem, std::move(periods));
      }
    }
    if (periodGroups.size() > 1) {
      std::vector<std::shared_ptr<MediaSource>> periods;
      for (auto& group : periodGroups) {
        std::vector<DashRepresentation> video;
        std::vector<DashRepresentation> audio;
        std::vector<DashRepresentation> other;
        for (auto& representation : group.second) {
          if (representation.mimeType.rfind("video/", 0) == 0) {
            video.push_back(std::move(representation));
          } else if (representation.mimeType.rfind("audio/", 0) == 0) {
            audio.push_back(std::move(representation));
          } else {
            other.push_back(std::move(representation));
          }
        }
        std::vector<std::shared_ptr<MediaSource>> children;
        if (!video.empty()) {
          children.push_back(std::make_shared<DashPeriodMediaSource>(
              mediaItem, std::move(video), factory, drm, manifest.dynamic, std::vector<DashEvent>{}, provider));
        }
        if (!audio.empty()) {
          children.push_back(std::make_shared<DashPeriodMediaSource>(
              mediaItem, std::move(audio), factory, drm, manifest.dynamic, std::vector<DashEvent>{}, provider));
        }
        for (auto& representation : other) {
          children.push_back(std::make_shared<DashPeriodMediaSource>(
              mediaItem, std::vector<DashRepresentation>{std::move(representation)}, factory, drm, manifest.dynamic, std::vector<DashEvent>{}, provider));
        }
        if (children.size() == 1) {
          periods.push_back(std::move(children.front()));
        } else if (!children.empty()) {
          periods.push_back(std::make_shared<MergingMediaSource>(std::move(children)));
        }
      }
      return std::make_shared<DashMultiPeriodMediaSource>(mediaItem, std::move(periods));
    }
    if (manifest.periods.size() == 1) {
      std::vector<std::vector<DashRepresentation>> adaptationGroups;
      for (const auto& adaptation : manifest.periods.front().adaptationSets) {
        std::vector<DashRepresentation> representations;
        for (const auto& representation : adaptation.representations) {
          if (!representation.segmentUrls.empty()) {
            representations.push_back(representation);
          }
        }
        if (!representations.empty()) {
          adaptationGroups.push_back(std::move(representations));
        }
      }
      if (!adaptationGroups.empty()) {
        return std::make_shared<DashPeriodMediaSource>(mediaItem, std::move(adaptationGroups),
            factory, drm, manifest.dynamic, manifest.events, true, provider);
      }
    }
    std::vector<std::shared_ptr<MediaSource>> sources;
    std::vector<DashRepresentation> videoRepresentations;
    std::vector<DashRepresentation> audioRepresentations;
    std::vector<DashRepresentation> otherRepresentations;
    for (const auto& representation : manifest.representations) {
      if (representation.segmentUrls.empty()) {
        continue;
      }
      if (representation.mimeType.rfind("video/", 0) == 0) {
        videoRepresentations.push_back(representation);
      } else if (representation.mimeType.rfind("audio/", 0) == 0) {
        audioRepresentations.push_back(representation);
      } else {
        otherRepresentations.push_back(representation);
      }
    }
    if (!videoRepresentations.empty()) {
      sources.push_back(std::make_shared<DashPeriodMediaSource>(
          mediaItem, std::move(videoRepresentations), factory, drm, manifest.dynamic, manifest.events, provider));
    }
    if (!audioRepresentations.empty()) {
      sources.push_back(std::make_shared<DashPeriodMediaSource>(
          mediaItem, std::move(audioRepresentations), factory, drm, manifest.dynamic, manifest.events, provider));
    }
    for (const auto& representation : otherRepresentations) {
      sources.push_back(std::make_shared<DashPeriodMediaSource>(
          mediaItem, std::vector<DashRepresentation>{representation}, factory, drm, manifest.dynamic, manifest.events, provider));
    }
    if (sources.empty()) {
      return std::make_shared<DashMediaSource>(mediaItem, factory, bandwidth);
    }
    if (sources.size() == 1) {
      return sources.front();
    }
    return std::make_shared<MergingMediaSource>(std::move(sources));
  };
  return std::make_shared<DeferredMediaSource>(mediaItem, std::move(build), "DASH");
}

} // namespace coral
