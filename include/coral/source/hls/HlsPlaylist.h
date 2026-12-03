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
#ifndef CORAL_PLAYBACK_SOURCE_HLS_PLAYLIST_H
#define CORAL_PLAYBACK_SOURCE_HLS_PLAYLIST_H

#include <coral/drm/DrmInitData.h>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace coral {

/** One variant of a multivariant HLS playlist. */
struct HlsRendition final {
  std::string type;
  std::string groupId;
  std::string name;
  std::string language;
  std::string uri;
  bool isDefault = false;
  bool autoSelect = false;
  bool forced = false;
  std::string channels;
  std::string characteristics;
  std::string instreamId;
};

struct HlsPart final {
  std::string uri;
  int64_t durationUs = 0;
  int64_t rangeStart = -1;
  int64_t rangeLength = -1;
  bool independent = false;
  bool gap = false;
  bool isPreload = false;
};

struct HlsPreloadHint final {
  std::string type;
  std::string uri;
  int64_t rangeStart = -1;
  int64_t rangeLength = -1;
};

struct HlsKey final {
  std::string method;
  std::string uri;
  std::string iv;
  std::string keyFormat;
  std::string keyFormatVersions;
};

struct HlsDateRange final {
  std::string id;
  std::string className;
  std::string startDate;
  std::string endDate;
  int64_t durationUs = 0;
  int64_t plannedDurationUs = 0;
  std::string xClientAttribute;
  std::map<std::string, std::string> attributes;
};

struct HlsSessionData final {
  std::string dataId;
  std::string value;
  std::string language;
  std::string uri;
};

struct HlsContentSteering final {
  std::string serverUri;
  std::string pathwayId;
};

struct HlsRenditionReport final {
  std::string uri;
  int64_t lastMediaSequence = -1;
  int64_t lastPart = -1;
};

struct HlsIFrameVariant final {
  std::string uri;
  int64_t bandwidth = 0;
  std::string codecs;
  int width = 0;
  int height = 0;
  int64_t averageBandwidth = 0;
  double frameRate = 0;
  std::string videoRange;
  std::string hdcpLevel;
  double score = 0;
  std::string closedCaptions;
};

struct HlsVariant final {
  std::string uri;
  std::string audioGroupId;
  std::string subtitleGroupId;
  std::string pathwayId;
  int64_t bandwidth = 0;
  std::string codecs;
  int width = 0;
  int height = 0;
  int64_t averageBandwidth = 0;
  double frameRate = 0;
  std::string videoRange;
  std::string hdcpLevel;
  double score = 0;
  std::string closedCaptions;
};

/** One media segment of an HLS media playlist. */
struct HlsSegment final {
  std::string uri;
  int64_t durationUs = 0;
  HlsKey key;
  /** The first byte of an EXT-X-BYTERANGE segment, or -1 for a whole resource. */
  int64_t rangeStart = -1;
  /** The length of an EXT-X-BYTERANGE segment, or -1 for a whole resource. */
  int64_t rangeLength = -1;
  /** Explicit start time of the segment on the period timeline, or -1 to accumulate durations. */
  int64_t startTimeUs = -1;
  /** The EXT-X-MEDIA-SEQUENCE number of the segment. */
  int64_t sequence = 0;
  /** Whether the segment starts a discontinuity. */
  bool discontinuity = false;
  /** The EXT-X-DISCONTINUITY-SEQUENCE active for this segment. */
  int64_t discontinuitySequence = 0;
  /** `EXT-X-GAP`: the segment is unavailable and should be skipped. */
  bool gap = false;
  /** The EXT-X-MAP active for this segment. */
  std::string initializationUri;
  int64_t initializationRangeStart = -1;
  int64_t initializationRangeLength = -1;
  /** EXT-X-PROGRAM-DATE-TIME in milliseconds since the Unix epoch, or -1. */
  int64_t programDateTimeMs = -1;
  /** DRM initialization data introduced by the EXT-X-KEY active at this segment. */
  DrmInitData drmInitData;
  /** Low-latency parts of this segment. */
  std::vector<HlsPart> parts;
};

/**
 * A parsed HLS playlist.
 *
 * <p>The parser keeps the two playlist kinds separate: a multivariant playlist carries variants and
 * a media playlist carries segments. The playback source always resolves a multivariant playlist to
 * one of its media playlists before it reads media.
 */
struct HlsPlaylist final {
  bool master = false;
  bool live = false;
  bool endList = false;
  bool encrypted = false;
  bool iFramesOnly = false;
  int version = 0;

  std::vector<HlsVariant> variants;
  std::vector<HlsIFrameVariant> iFrameVariants;
  std::vector<HlsSessionData> sessionData;
  std::vector<HlsDateRange> dateRanges;
  std::vector<HlsRenditionReport> renditionReports;
  HlsContentSteering contentSteering;
  bool hasContentSteering = false;
  int64_t skippedSegments = 0;
  bool independentSegments = false;
  std::vector<HlsRendition> renditions;
  std::vector<HlsKey> keys;
  /** `EXT-X-SESSION-KEY` entries from a multivariant playlist. */
  std::vector<HlsKey> sessionKeys;
  DrmInitData drmInitData;
  std::vector<HlsSegment> segments;
  /** Parts of the next segment that has no complete segment URI yet. */
  std::vector<HlsPart> trailingParts;
  std::string initializationUri;
  int64_t initializationRangeStart = -1;
  int64_t initializationRangeLength = -1;
  int64_t targetDurationUs = 0;
  /** `EXT-X-START:TIME-OFFSET`, in microseconds; 0 when absent. */
  int64_t startOffsetUs = 0;
  bool startPrecise = false;
  /** `EXT-X-DEFINE` variables. */
  std::map<std::string, std::string> variables;
  /** `EXT-X-DEFINE:IMPORT` names declared by a media playlist. */
  std::vector<std::string> importedVariables;
  int64_t mediaSequence = 0;
  int64_t discontinuitySequence = 0;
  int64_t partTargetDurationUs = 0;
  int64_t holdBackUs = 0;
  int64_t partHoldBackUs = 0;
  int64_t canSkipUntilUs = 0;
  bool canBlockReload = false;
  HlsPreloadHint preloadHint;

  /** The sum of the segment durations, or 0 when the playlist has no EXTINF values. */
  [[nodiscard]] int64_t getDurationUs() const {
    int64_t durationUs = 0;
    for (const auto& segment : segments) {
      durationUs += segment.durationUs;
    }
    return durationUs;
  }
};

/** Parses an HLS multivariant or media playlist. */
class HlsPlaylistParser final {
public:
  /**
   * @param url The absolute url of the playlist, used to resolve the relative uris in it.
   * @param content The playlist text.
   */
  [[nodiscard]] static HlsPlaylist parse(const std::string& url, const std::string& content,
      const std::map<std::string, std::string>& inheritedVariables = {});

  /** Resolves a relative uri against the url of the playlist that contains it. */
  [[nodiscard]] static std::string resolveUrl(const std::string& baseUrl, const std::string& uri);

  HlsPlaylistParser() = delete;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_HLS_PLAYLIST_H
