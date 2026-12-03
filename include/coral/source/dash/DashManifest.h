/*
 * Copyright (C) 2026 The Coral Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
#ifndef CORAL_PLAYBACK_SOURCE_DASH_MANIFEST_H
#define CORAL_PLAYBACK_SOURCE_DASH_MANIFEST_H

#include <coral/drm/DrmInitData.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <optional>
#include <vector>

namespace coral {

/** One DASH representation and the SegmentTemplate that describes its media segments. */
struct DashRepresentation final {
  std::string id;
  std::string mimeType;
  std::string codecs;
  std::string language;
  std::string label;
  std::string role;
  std::string accessibility;
  std::string selectionSet;
  int bandwidth = 0;
  int width = 0;
  int height = 0;

  std::string baseUrl;
  /** All BaseURL alternatives available at this representation/adaptation level. */
  std::vector<std::string> baseUrls;
  std::string singleFileUrl;
  std::string initializationTemplate;
  std::string mediaTemplate;
  int64_t startNumber = 1;
  int64_t timescale = 1;
  int64_t segmentDuration = 0;
  int64_t segmentCount = 0;
  std::vector<std::string> segmentUrls;
  std::vector<int64_t> segmentDurationsUs;
  std::vector<int64_t> segmentTimesUs;
  std::vector<int64_t> segmentTimes;
  std::vector<int64_t> segmentRangeStarts;
  std::vector<int64_t> segmentRangeLengths;
  std::vector<int64_t> segmentStartTimesUs;
  int64_t presentationTimeOffsetUs = 0;
  /** `availabilityTimeOffset` in microseconds; 0 means unavailable/not specified. */
  int64_t availabilityTimeOffsetUs = 0;
  /** `availabilityTimeComplete`, defaults to true per DASH. */
  bool availabilityTimeComplete = true;
  int64_t periodStartUs = 0;
  int64_t periodDurationUs = 0;
  DrmInitData drmInitData;
  std::string initializationUrl;
  int64_t indexRangeStart = -1;
  int64_t indexRangeLength = -1;
  int64_t initializationRangeStart = -1;
  int64_t initializationRangeLength = -1;
};

/** One DASH AdaptationSet, preserving the grouping the flat representation list loses. */
struct DashAdaptationSet final {
  std::string id;
  std::string group;
  std::string mimeType;
  std::string codecs;
  std::string language;
  std::string label;
  std::string role;
  std::string accessibility;
  std::string selectionSet;
  int width = 0;
  int height = 0;
  std::vector<DashRepresentation> representations;
};

/** One DASH Period with its AdaptationSets. */
struct DashPeriod final {
  std::string id;
  int64_t startUs = 0;
  int64_t durationUs = 0;
  std::vector<DashAdaptationSet> adaptationSets;
};

struct DashProgramInformation final {
  std::string title;
  std::string source;
  std::string copyright;
  std::string language;
  std::string moreInformationUrl;
};

/** A parsed DASH MPD, with both the flat representation list and the Period/AdaptationSet tree. */
struct DashUtcTiming final {
  std::string schemeIdUri;
  std::string value;
};

/** One DASH EventStream event. */
struct DashEvent final {
  std::string schemeIdUri;
  std::string value;
  std::string id;
  int64_t periodStartUs = 0;
  int64_t presentationTimeUs = 0;
  int64_t durationUs = 0;
  std::string messageData;
};

struct DashManifest final {
  int64_t durationUs = 0;
  bool dynamic = false;
  /** MPD Location, resolved against the manifest URL; empty when absent. */
  std::string location;
  int64_t availabilityStartTimeMs = -1;
  int64_t availabilityEndTimeMs = -1;
  int64_t publishTimeMs = -1;
  int64_t minimumUpdatePeriodUs = 0;
  int64_t timeShiftBufferDepthUs = 0;
  int64_t suggestedPresentationDelayUs = 0;
  /** UTCTiming scheme and value from the MPD, retained for the clock source. */
  std::string utcTimingSchemeIdUri;
  std::string utcTimingValue;
  std::vector<DashUtcTiming> utcTimings;
  DashProgramInformation programInformation;
  /** Offset to add to the local clock when resolving the live edge. */
  int64_t utcTimingOffsetMs = 0;
  bool utcTimingResolved = false;

  struct ServiceDescription {
    bool present = false;
    double targetLatencySeconds = -1.0;
    std::string latencyType;
    double minPlaybackRate = 1.0;
    double maxPlaybackRate = 1.0;
  } serviceDescription;

  struct AvailabilityWindow {
    int64_t startUs = 0;
    int64_t endUs = 0;
  };

  /** Merges a refreshed MPD into this one, appending only new segments. */
  bool mergeFrom(const DashManifest& updated);

  /** Drops segments that have left the live availability window. */
  size_t trimToAvailabilityWindow(int64_t nowMs);

  /** Whether a dynamic MPD is due for a reload at {@code nowMs}. */
  [[nodiscard]] bool needsRefresh(int64_t nowMs, int64_t lastUpdateMs) const {
    if (!dynamic || minimumUpdatePeriodUs <= 0) {
      return false;
    }
    return nowMs - lastUpdateMs >= minimumUpdatePeriodUs / 1000;
  }

  /** The seekable live window for a dynamic MPD at {@code nowMs}, or nullopt if unavailable. */
  [[nodiscard]] std::optional<AvailabilityWindow> getAvailabilityWindow(
      int64_t nowMs) const {
    if (!dynamic || availabilityStartTimeMs < 0) {
      return std::nullopt;
    }
    int64_t presentationDelayUs = suggestedPresentationDelayUs;
    if (presentationDelayUs <= 0 && serviceDescription.targetLatencySeconds >= 0) {
      presentationDelayUs =
          static_cast<int64_t>(serviceDescription.targetLatencySeconds * 1'000'000.0);
    }
    int64_t availabilityOffsetUs = 0;
    for (const auto& representation : representations) {
      availabilityOffsetUs = std::max(availabilityOffsetUs,
          representation.availabilityTimeOffsetUs);
    }
    const int64_t liveEdgeUs = (nowMs - availabilityStartTimeMs) * 1000 -
        presentationDelayUs + availabilityOffsetUs;
    const int64_t startUs = timeShiftBufferDepthUs > 0
        ? liveEdgeUs - timeShiftBufferDepthUs
        : 0;
    return AvailabilityWindow{startUs, liveEdgeUs};
  }
  std::vector<DashRepresentation> representations;
  std::vector<DashPeriod> periods;
  std::vector<DashEvent> events;
};

/** Parses the subset of MPD that the DASH media source uses. */
class DashManifestParser final {
public:
  /**
   * @param url The absolute url of the MPD, used to resolve its relative urls.
   * @param content The MPD text.
   */
  [[nodiscard]] static DashManifest parse(const std::string& url, const std::string& content);

  /** Resolves a relative uri against the url of the MPD. */
  [[nodiscard]] static std::string resolveUrl(const std::string& baseUrl, const std::string& uri);

  /** Parses an ISO-8601 UTC timestamp to milliseconds since the Unix epoch. */
  [[nodiscard]] static int64_t parseUtcDateTimeMs(const std::string& value);

  DashManifestParser() = delete;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_DASH_MANIFEST_H
