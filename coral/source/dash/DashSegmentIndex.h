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
#ifndef CORAL_PLAYBACK_SOURCE_DASH_DASH_SEGMENT_INDEX_H
#define CORAL_PLAYBACK_SOURCE_DASH_DASH_SEGMENT_INDEX_H

#include <cstdint>
#include <vector>

namespace coral {

/**
 * Runtime DASH segment index.
 *
 * <p>Counterpart of ExoPlayer's {@code DashSegmentIndex}. A representation can resolve a segment
 * number from a time, and a time/duration from a segment number, without rebuilding the chunk
 * list. {@link VectorDashSegmentIndex} is the vector-backed implementation used by the current
 * manifest parser.
 */
class DashSegmentIndex {
public:
  virtual ~DashSegmentIndex() = default;

  [[nodiscard]] virtual int getSegmentCount() const = 0;
  /** Returns the segment number containing @p timeUs, or -1 when outside the index. */
  [[nodiscard]] virtual int getSegmentNum(int64_t timeUs) const = 0;
  [[nodiscard]] virtual int64_t getTimeUs(int segmentNum) const = 0;
  [[nodiscard]] virtual int64_t getDurationUs(int segmentNum) const = 0;
};

/** A contiguous segment index backed by start/duration vectors. */
class VectorDashSegmentIndex final : public DashSegmentIndex {
public:
  VectorDashSegmentIndex(std::vector<int64_t> startTimesUs,
      std::vector<int64_t> durationsUs);

  [[nodiscard]] int getSegmentCount() const override;
  [[nodiscard]] int getSegmentNum(int64_t timeUs) const override;
  [[nodiscard]] int64_t getTimeUs(int segmentNum) const override;
  [[nodiscard]] int64_t getDurationUs(int segmentNum) const override;

private:
  std::vector<int64_t> startTimesUs_;
  std::vector<int64_t> durationsUs_;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_DASH_DASH_SEGMENT_INDEX_H
