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
#ifndef CORAL_PLAYBACK_SOURCE_SMOOTHSTREAMING_MANIFEST_H
#define CORAL_PLAYBACK_SOURCE_SMOOTHSTREAMING_MANIFEST_H

#include <cstdint>
#include <string>
#include <vector>

namespace coral {

/** One SmoothStreaming QualityLevel. */
struct SmoothStreamQuality final {
  int index = 0;
  int bitrate = 0;
  std::string fourCC;
  std::vector<uint8_t> codecPrivateData;
  int width = 0;
  int height = 0;
  int samplingRate = 0;
  int channels = 0;
  int audioTag = 0;
  int packetSize = 0;
  std::string language;
};

/** One `<c>` fragment entry, in StreamIndex ticks. */
struct SmoothStreamFragment final {
  int64_t startTicks = 0;
  int64_t durationTicks = 0;
};

/** One SmoothStreaming StreamIndex. */
struct SmoothStreamIndex final {
  std::string type;
  std::string subType;
  std::string name;
  std::string language;
  std::string urlTemplate;
  int64_t timescale = 10'000'000;
  int chunkCount = 0;
  int maxWidth = 0;
  int maxHeight = 0;
  int displayWidth = 0;
  int displayHeight = 0;
  std::vector<SmoothStreamQuality> qualities;
  std::vector<SmoothStreamFragment> fragments;

  [[nodiscard]] int64_t getChunkStartUs(size_t index) const;
  [[nodiscard]] int64_t getChunkDurationUs(size_t index) const;
  [[nodiscard]] std::string buildRequestUri(size_t qualityIndex, size_t chunkIndex) const;
};

/** Parsed SmoothStreaming client manifest. */
struct SmoothStreamingManifest final {
  int majorVersion = 0;
  int minorVersion = 0;
  int64_t timescale = 10'000'000;
  int64_t durationTicks = 0;
  int64_t dvrWindowTicks = 0;
  bool isLive = false;
  int lookAheadCount = -1;
  std::string protectionSystemId;
  std::vector<uint8_t> protectionData;
  std::vector<SmoothStreamIndex> streams;

  [[nodiscard]] int64_t getDurationUs() const {
    return timescale > 0 ? durationTicks * 1'000'000 / timescale : 0;
  }
  /** The DVR window length, or 0 when the manifest did not advertise one. */
  [[nodiscard]] int64_t getDvrWindowUs() const {
    return timescale > 0 ? dvrWindowTicks * 1'000'000 / timescale : 0;
  }
  [[nodiscard]] bool isProtected() const { return !protectionSystemId.empty(); }
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_SMOOTHSTREAMING_MANIFEST_H
