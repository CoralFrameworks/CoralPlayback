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
#ifndef CORAL_PLAYBACK_SOURCE_CHUNK_TIMESTAMP_ADJUSTER_H
#define CORAL_PLAYBACK_SOURCE_CHUNK_TIMESTAMP_ADJUSTER_H

#include <cstdint>
#include <mutex>

namespace coral {

/**
 * Adjusts and offsets sample timestamps, including MPEG-2 TS 33-bit wrap handling.
 *
 * <p>Direct counterpart of ExoPlayer's {@code TimestampAdjuster}. The first adjusted sample is
 * mapped to {@code firstSampleTimestampUs}; subsequent samples preserve their relative distance.
 * {@link #kModeNoOffset} disables the offset and leaves only TS wrap handling.
 */
class TimestampAdjuster final {
public:
  static constexpr int64_t kModeNoOffset = INT64_MAX;
  static constexpr int64_t kModeShared = INT64_MAX - 1;

  explicit TimestampAdjuster(int64_t firstSampleTimestampUs);

  [[nodiscard]] int64_t getFirstSampleTimestampUs() const;
  [[nodiscard]] int64_t getLastAdjustedTimestampUs() const;
  [[nodiscard]] int64_t getTimestampOffsetUs() const;
  [[nodiscard]] bool isInitialized() const;

  /** Resets the adjuster to a desired first sample timestamp, or a mode constant. */
  void reset(int64_t firstSampleTimestampUs);

  /** Offsets a sample timestamp in microseconds. */
  int64_t adjustSampleTimestamp(int64_t timeUs);

  /** Scales and offsets a 90 kHz MPEG-2 TS PTS, accounting for wrap. */
  int64_t adjustTsTimestamp(int64_t pts90Khz);

  [[nodiscard]] static int64_t ptsToUs(int64_t pts);
  [[nodiscard]] static int64_t usToWrappedPts(int64_t us);
  [[nodiscard]] static int64_t usToNonWrappedPts(int64_t us);

private:
  static constexpr int64_t kMaxPtsPlusOne = 0x200000000LL;

  mutable std::mutex mutex_;
  int64_t firstSampleTimestampUs_;
  int64_t timestampOffsetUs_ = INT64_MIN;
  int64_t lastUnadjustedTimestampUs_ = INT64_MIN;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_CHUNK_TIMESTAMP_ADJUSTER_H
