#include "DashPeriodMediaSource.h"

#include <coral/drm/DrmKeySystem.h>

#include <coral/source/chunk/MultiStreamChunkMediaPeriod.h>
#include <coral/source/dash/EventSampleStream.h>
#include <coral/source/SinglePeriodTimeline.h>
#include <coral/selection/TrackGroup.h>
#include <coral/source/chunk/ChunkMediaPeriod.h>

#include <coral/media/Format.h>
#include <coral/source/hls/HlsPlaylist.h>

#include <coral/source/dash/DashChunkSource.h>
#include <coral/source/dash/PlayerEmsgHandler.h>

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace coral {

namespace {
std::shared_ptr<DrmSessionManager> resolveDrmManager(
    const std::shared_ptr<DrmSessionManagerProvider>& provider,
    const std::shared_ptr<DrmSessionManager>& fallback,
    const DrmInitData& initData) {
  return provider != nullptr ? provider->get(initData) : fallback;
}

std::vector<HlsSegment> segmentsForRepresentation(const DashRepresentation& representation) {
  std::vector<HlsSegment> segments;
  segments.reserve(representation.segmentUrls.size());
  for (size_t i = 0; i < representation.segmentUrls.size(); ++i) {
    const int64_t segmentDurationUs =
        i < representation.segmentDurationsUs.size() && representation.segmentDurationsUs[i] > 0
            ? representation.segmentDurationsUs[i]
            : (representation.timescale > 0 && representation.segmentDuration > 0
                   ? representation.segmentDuration * 1'000'000 / representation.timescale
                   : 1'000'000);
    HlsSegment segment;
    segment.uri = representation.segmentUrls[i];
    segment.durationUs = segmentDurationUs;
    if (i < representation.segmentRangeStarts.size() &&
        i < representation.segmentRangeLengths.size()) {
      segment.rangeStart = representation.segmentRangeStarts[i];
      segment.rangeLength = representation.segmentRangeLengths[i];
    }
    if (i < representation.segmentStartTimesUs.size()) {
      segment.startTimeUs = representation.segmentStartTimesUs[i];
    }
    segments.push_back(std::move(segment));
  }
  return segments;
}

std::vector<std::vector<DashRepresentation>> singleGroup(
    std::vector<DashRepresentation> representations) {
  std::vector<std::vector<DashRepresentation>> groups;
  if (!representations.empty()) {
    groups.push_back(std::move(representations));
  }
  return groups;
}
} // namespace
DashPeriodMediaSource::DashPeriodMediaSource(std::shared_ptr<MediaItem> mediaItem,
    std::vector<DashRepresentation> representations,
    AVDataSourceFactory dataSourceFactory,
    std::shared_ptr<DrmSessionManager> drmSessionManager,
    const bool isDynamic,
    std::vector<DashEvent> manifestEvents)
    : DashPeriodMediaSource(std::move(mediaItem), std::move(representations),
          std::move(dataSourceFactory), std::move(drmSessionManager), isDynamic,
          std::move(manifestEvents), nullptr) {
}

DashPeriodMediaSource::DashPeriodMediaSource(std::shared_ptr<MediaItem> mediaItem,
    std::vector<DashRepresentation> representations,
    AVDataSourceFactory dataSourceFactory,
    std::shared_ptr<DrmSessionManager> drmSessionManager,
    const bool isDynamic,
    std::vector<DashEvent> manifestEvents,
    std::shared_ptr<DrmSessionManagerProvider> drmSessionManagerProvider)
    : DashPeriodMediaSource(std::move(mediaItem), singleGroup(std::move(representations)),
          std::move(dataSourceFactory), std::move(drmSessionManager), isDynamic,
          std::move(manifestEvents), true, std::move(drmSessionManagerProvider)) {
}

DashPeriodMediaSource::DashPeriodMediaSource(std::shared_ptr<MediaItem> mediaItem,
    std::vector<std::vector<DashRepresentation>> adaptationGroups,
    AVDataSourceFactory dataSourceFactory,
    std::shared_ptr<DrmSessionManager> drmSessionManager,
    const bool isDynamic,
    std::vector<DashEvent> manifestEvents,
    const bool adaptationGroupsTag)
    : DashPeriodMediaSource(std::move(mediaItem), std::move(adaptationGroups),
          std::move(dataSourceFactory), std::move(drmSessionManager), isDynamic,
          std::move(manifestEvents), adaptationGroupsTag, nullptr) {
}

DashPeriodMediaSource::DashPeriodMediaSource(std::shared_ptr<MediaItem> mediaItem,
    std::vector<std::vector<DashRepresentation>> adaptationGroups,
    AVDataSourceFactory dataSourceFactory,
    std::shared_ptr<DrmSessionManager> drmSessionManager,
    const bool isDynamic,
    std::vector<DashEvent> manifestEvents,
    const bool,
    std::shared_ptr<DrmSessionManagerProvider> drmSessionManagerProvider) {
  mediaItem_ = std::move(mediaItem);
  adaptationGroups_ = std::move(adaptationGroups);
  dataSourceFactory_ = std::move(dataSourceFactory);
  drmSessionManager_ = std::move(drmSessionManager);
  drmSessionManagerProvider_ = std::move(drmSessionManagerProvider);
  isDynamic_ = isDynamic;
  manifestEvents_ = std::move(manifestEvents);
  for (const auto& group : adaptationGroups_) {
    for (const auto& representation : group) {
      representations_.push_back(representation);
    }
  }
  if (!representations_.empty()) {
    periodStartUs_ = representations_.front().periodStartUs;
  }
  if (isDynamic_) {
    int64_t firstStartUs = -1;
    for (const auto& representation : representations_) {
      if (!representation.segmentStartTimesUs.empty()) {
        firstStartUs = firstStartUs < 0
            ? representation.segmentStartTimesUs.front()
            : std::min(firstStartUs, representation.segmentStartTimesUs.front());
      }
    }
    if (firstStartUs > 0) {
      liveStartOffsetUs_ = firstStartUs;
      for (auto& representation : representations_) {
        for (auto& startUs : representation.segmentStartTimesUs) {
          startUs = std::max<int64_t>(0, startUs - liveStartOffsetUs_);
        }
      }
    }
  }
  int64_t durationUs = 0;
  for (const auto& representation : representations_) {
    int64_t representationDurationUs = 0;
    for (size_t i = 0; i < representation.segmentUrls.size(); ++i) {
      if (i < representation.segmentDurationsUs.size() &&
          representation.segmentDurationsUs[i] > 0) {
        representationDurationUs += representation.segmentDurationsUs[i];
      } else {
        representationDurationUs +=
            representation.timescale > 0 && representation.segmentDuration > 0
                ? representation.segmentDuration * 1'000'000 / representation.timescale
                : 1'000'000;
      }
    }
    durationUs = std::max(durationUs, representationDurationUs);
  }
  timelineDurationUs_ = durationUs;
  if (isDynamic_) {
    int64_t targetDurationUs = 2'000'000;
    if (!representations_.empty() && !representations_.front().segmentDurationsUs.empty()) {
      targetDurationUs = representations_.front().segmentDurationsUs.back();
    }
    timeline_ = std::make_shared<SinglePeriodTimeline>(
        Definitions::kTimeUnset, durationUs + targetDurationUs * 2, 0,
        std::max<int64_t>(0, durationUs - targetDurationUs), true, true, true, mediaItem_);
  } else {
    timeline_ = std::make_shared<SinglePeriodTimeline>(durationUs, true, false, false, mediaItem_);
  }
}

void DashPeriodMediaSource::prepareSourceInternal() {
  refreshSourceInfo(timeline_);
}

void DashPeriodMediaSource::releaseSourceInternal() {
  for (const auto& period : periods_) {
  }
  periods_.clear();
  chunkSources_.clear();
}

bool DashPeriodMediaSource::appendManifest(const DashManifest& updated) {
  if (adaptationGroups_.size() > 1) {
    bool changed = false;
    lastAppendedSegmentCount_ = 0;
    for (size_t groupIndex = 0; groupIndex < adaptationGroups_.size(); ++groupIndex) {
      auto& group = adaptationGroups_[groupIndex];
      std::vector<DashRepresentation> updatedGroup;
      updatedGroup.reserve(group.size());
      bool groupChanged = false;
      for (const auto& representation : group) {
        auto updatedIt = std::find_if(updated.representations.begin(),
            updated.representations.end(),
            [&representation](const DashRepresentation& candidate) {
              return candidate.id == representation.id &&
                     candidate.periodStartUs == representation.periodStartUs;
            });
        if (updatedIt == updated.representations.end()) {
          updatedGroup.push_back(representation);
          continue;
        }
        if (updatedIt->segmentUrls.size() != representation.segmentUrls.size()) {
          lastAppendedSegmentCount_ += updatedIt->segmentUrls.size() > representation.segmentUrls.size()
              ? updatedIt->segmentUrls.size() - representation.segmentUrls.size()
              : 0;
          groupChanged = true;
        }
        updatedGroup.push_back(*updatedIt);
      }
      if (!groupChanged) {
        continue;
      }
      group = updatedGroup;
      if (groupIndex < chunkSources_.size() && !updatedGroup.empty()) {
        chunkSources_[groupIndex]->updateRepresentations(updatedGroup);
      }
      changed = true;
    }
    if (changed) {
      representations_.clear();
      for (const auto& group : adaptationGroups_) {
        representations_.insert(representations_.end(), group.begin(), group.end());
      }
    }
    return changed;
  }
  bool changed = false;
  lastAppendedSegmentCount_ = 0;
  for (const auto& updatedRepresentation : updated.representations) {
    auto existing = std::find_if(representations_.begin(), representations_.end(),
        [&updatedRepresentation](const DashRepresentation& representation) {
          return representation.id == updatedRepresentation.id &&
                 representation.periodStartUs == updatedRepresentation.periodStartUs;
        });
    if (existing == representations_.end()) {
      continue;
    }
    const size_t variantIndex =
        static_cast<size_t>(std::distance(representations_.begin(), existing));
    auto updatedSegments = segmentsForRepresentation(updatedRepresentation);
    if (isDynamic_ && liveStartOffsetUs_ > 0) {
      for (auto& segment : updatedSegments) {
        segment.startTimeUs = std::max<int64_t>(0, segment.startTimeUs - liveStartOffsetUs_);
      }
    }
    std::vector<HlsSegment> added;
    for (const auto& segment : updatedSegments) {
      const bool alreadyKnown = std::any_of(existing->segmentUrls.begin(),
          existing->segmentUrls.end(),
          [&segment](const std::string& url) { return url == segment.uri; });
      if (!alreadyKnown) {
        added.push_back(segment);
      }
    }
    if (added.empty()) {
      continue;
    }
    for (const auto& period : periods_) {
    }
    *existing = updatedRepresentation;
    lastAppendedSegmentCount_ += added.size();
    changed = true;
  }
  if (changed) {
    for (const auto& chunkSource : chunkSources_) {
      chunkSource->updateRepresentations(representations_);
    }
  }
  if (changed && isDynamic_) {
    int64_t durationUs = 0;
    for (const auto& representation : representations_) {
      int64_t representationDurationUs = 0;
      for (size_t i = 0; i < representation.segmentUrls.size(); ++i) {
        representationDurationUs +=
            i < representation.segmentDurationsUs.size() &&
                representation.segmentDurationsUs[i] > 0
            ? representation.segmentDurationsUs[i]
            : (representation.timescale > 0 && representation.segmentDuration > 0
                   ? representation.segmentDuration * 1'000'000 / representation.timescale
                   : 1'000'000);
      }
      durationUs = std::max(durationUs, representationDurationUs);
    }
    if (durationUs != timelineDurationUs_) {
      timelineDurationUs_ = durationUs;
      int64_t targetDurationUs = 2'000'000;
      if (!representations_.empty() && !representations_.front().segmentDurationsUs.empty()) {
        targetDurationUs = representations_.front().segmentDurationsUs.back();
      }
      timeline_ = std::make_shared<SinglePeriodTimeline>(Definitions::kTimeUnset,
          durationUs + targetDurationUs * 2, 0,
          std::max<int64_t>(0, durationUs - targetDurationUs), true, true, true, mediaItem_);
      refreshSourceInfo(timeline_);
    }
  }
  return changed;
}
std::shared_ptr<MediaPeriod> DashPeriodMediaSource::createPeriod(const MediaPeriodId id,
    const std::shared_ptr<Allocator>& allocator,
    const int64_t startPositionUs) {
  static_cast<void>(id);
  static_cast<void>(startPositionUs);
  const char* chunkFlag = std::getenv("CORAL_USE_DASH_CHUNK_CORE");
  const bool chunkEnabled = chunkFlag == nullptr || std::string(chunkFlag) != "0";
  // Any DRM scheme can use the chunk path when a matching DrmSessionManager was supplied.
  const bool hasDrm = std::any_of(representations_.begin(), representations_.end(),
      [](const DashRepresentation& representation) {
        return !representation.drmInitData.isEmpty();
      });
  const bool chunkDrmCompatible = !hasDrm || drmSessionManager_ != nullptr;
  if (chunkEnabled && adaptationGroups_.size() > 1 && chunkDrmCompatible) {
    std::vector<ChunkMediaStream> streams;
    streams.reserve(adaptationGroups_.size());
    for (const auto& group : adaptationGroups_) {
      if (group.empty()) {
        continue;
      }
      const auto& first = group.front();
      const MediaType mediaType = first.mimeType.rfind("video/", 0) == 0
          ? MediaType::kMediaTypeVideo
          : (first.mimeType.rfind("audio/", 0) == 0
                 ? MediaType::kMediaTypeAudio
                 : MediaType::kMediaTypeSubtitle);
      std::vector<std::shared_ptr<MediaFormat>> formats;
      formats.reserve(group.size());
      for (const auto& representation : group) {
        auto format = mediaType == MediaType::kMediaTypeVideo
            ? MediaFormat::CreateVideoFormat(representation.mimeType, representation.width,
                  representation.height)
            : (mediaType == MediaType::kMediaTypeAudio
                  ? MediaFormat::CreateAudioFormat(representation.mimeType, 0, 0)
                  : MediaFormat::CreateSubtitleFormat(representation.mimeType));
        format->setCodecs(representation.codecs);
        format->setLanguage(representation.language);
        format->setAverageBitrate(representation.bandwidth);
        formats.push_back(std::move(format));
      }
      auto source = std::make_shared<DashChunkSource>(group, dataSourceFactory_);
      auto dispatcher = createEventDispatcher(id);
      auto emsgHandler = std::make_shared<PlayerEmsgHandler>(
          [dispatcher](const EmsgEvent& event) { dispatcher.emsg(event); });
      source->setEmsgHandler(emsgHandler);
      if (!manifestEvents_.empty()) {
        std::vector<EmsgEvent> events;
        events.reserve(manifestEvents_.size());
        for (const auto& manifestEvent : manifestEvents_) {
          EmsgEvent event;
          event.schemeIdUri = manifestEvent.schemeIdUri;
          event.value = manifestEvent.value;
          event.id = static_cast<uint32_t>(std::strtoul(manifestEvent.id.c_str(), nullptr, 10));
          event.presentationTimeUs = manifestEvent.presentationTimeUs;
          event.durationUs = manifestEvent.durationUs;
          event.messageData = manifestEvent.messageData;
          events.push_back(std::move(event));
        }
        emsgHandler->scheduleManifestEvents(events);
      }
      ChunkMediaStream stream;
      stream.mediaType = mediaType;
      stream.chunkSource = source;
      stream.trackGroup = std::make_shared<TrackGroup>(mediaType, formats);
      stream.drmSessionManager = resolveDrmManager(
          drmSessionManagerProvider_, drmSessionManager_, first.drmInitData);
      stream.drmInitData = first.drmInitData;
      streams.push_back(std::move(stream));
      chunkSources_.push_back(std::move(source));
    }
    if (!streams.empty()) {
      std::vector<EventMediaStream> eventStreams;
      if (!manifestEvents_.empty()) {
        auto eventFormat = MediaFormat::CreateSubtitleFormat("application/emsg");
        eventFormat->setId(0);
        EventMediaStream eventStream;
        eventStream.trackGroup = std::make_shared<TrackGroup>(
            MediaType::kMediaTypeSubtitle, eventFormat);
        eventStream.stream = std::make_shared<EventSampleStream>(
            manifestEvents_, eventFormat);
        eventStreams.push_back(std::move(eventStream));
      }
      auto period = std::make_shared<MultiStreamChunkMediaPeriod>(
          std::move(streams), allocator, std::move(eventStreams));
      periods_.push_back(period);
      return period;
    }
  }
  if (chunkEnabled && !representations_.empty() && chunkDrmCompatible) {
    const auto& first = representations_.front();
    const MediaType mediaType = first.mimeType.rfind("video/", 0) == 0
        ? MediaType::kMediaTypeVideo
        : (first.mimeType.rfind("audio/", 0) == 0
               ? MediaType::kMediaTypeAudio
               : MediaType::kMediaTypeSubtitle);
    std::vector<std::shared_ptr<MediaFormat>> formats;
    formats.reserve(representations_.size());
    for (const auto& representation : representations_) {
      auto format = mediaType == MediaType::kMediaTypeVideo
          ? MediaFormat::CreateVideoFormat(representation.mimeType, representation.width,
                representation.height)
          : (mediaType == MediaType::kMediaTypeAudio
                ? MediaFormat::CreateAudioFormat(representation.mimeType, 0, 0)
                : MediaFormat::CreateSubtitleFormat(representation.mimeType));
      format->setCodecs(representation.codecs);
      format->setLanguage(representation.language);
      format->setAverageBitrate(representation.bandwidth);
      formats.push_back(std::move(format));
    }
    auto trackGroup = std::make_shared<TrackGroup>(mediaType, formats);
    auto source = std::make_shared<DashChunkSource>(representations_, dataSourceFactory_);
    auto dispatcher = createEventDispatcher(id);
    auto emsgHandler = std::make_shared<PlayerEmsgHandler>(
        [dispatcher](const EmsgEvent& event) { dispatcher.emsg(event); });
    source->setEmsgHandler(emsgHandler);
    if (!manifestEvents_.empty()) {
      std::vector<EmsgEvent> events;
      events.reserve(manifestEvents_.size());
      for (const auto& manifestEvent : manifestEvents_) {
        EmsgEvent event;
        event.schemeIdUri = manifestEvent.schemeIdUri;
        event.value = manifestEvent.value;
        event.id = static_cast<uint32_t>(std::strtoul(manifestEvent.id.c_str(), nullptr, 10));
        event.presentationTimeUs = manifestEvent.presentationTimeUs;
        event.durationUs = manifestEvent.durationUs;
        event.messageData = manifestEvent.messageData;
        events.push_back(std::move(event));
      }
      emsgHandler->scheduleManifestEvents(events);
    }
    if (!manifestEvents_.empty()) {
      ChunkMediaStream stream;
      stream.mediaType = mediaType;
      stream.chunkSource = source;
      stream.trackGroup = trackGroup;
      stream.drmSessionManager = resolveDrmManager(
          drmSessionManagerProvider_, drmSessionManager_, first.drmInitData);
      stream.drmInitData = first.drmInitData;
      auto eventFormat = MediaFormat::CreateSubtitleFormat("application/emsg");
      eventFormat->setId(0);
      EventMediaStream eventStream;
      eventStream.trackGroup = std::make_shared<TrackGroup>(
          MediaType::kMediaTypeSubtitle, eventFormat);
      eventStream.stream = std::make_shared<EventSampleStream>(
          manifestEvents_, eventFormat);
      auto period = std::make_shared<MultiStreamChunkMediaPeriod>(
          std::vector<ChunkMediaStream>{std::move(stream)}, allocator,
          std::vector<EventMediaStream>{std::move(eventStream)});
      chunkSources_.push_back(source);
      periods_.push_back(period);
      return period;
    }
    auto period = std::make_shared<ChunkMediaPeriod>(source, mediaType, allocator, trackGroup,
        resolveDrmManager(drmSessionManagerProvider_, drmSessionManager_, first.drmInitData),
        first.drmInitData);
    chunkSources_.push_back(source);
    periods_.push_back(period);
    return period;
  }
  return nullptr;
}

void DashPeriodMediaSource::releasePeriod(const std::shared_ptr<MediaPeriod>& mediaPeriod) {
  periods_.erase(std::remove(periods_.begin(), periods_.end(), mediaPeriod), periods_.end());
}

} // namespace coral
