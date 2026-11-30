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
#include <coral/source/chunk/TimestampAdjuster.h>

#include <algorithm>
#include <cstdlib>

namespace coral {

TimestampAdjuster::TimestampAdjuster(const int64_t firstSampleTimestampUs) {
  reset(firstSampleTimestampUs);
}

int64_t TimestampAdjuster::getFirstSampleTimestampUs() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return firstSampleTimestampUs_ == kModeNoOffset || firstSampleTimestampUs_ == kModeShared
      ? INT64_MIN
      : firstSampleTimestampUs_;
}

int64_t TimestampAdjuster::getLastAdjustedTimestampUs() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return lastUnadjustedTimestampUs_ != INT64_MIN
      ? lastUnadjustedTimestampUs_ + timestampOffsetUs_
      : (firstSampleTimestampUs_ == kModeNoOffset || firstSampleTimestampUs_ == kModeShared
             ? INT64_MIN
             : firstSampleTimestampUs_);
}

int64_t TimestampAdjuster::getTimestampOffsetUs() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return timestampOffsetUs_;
}

bool TimestampAdjuster::isInitialized() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return timestampOffsetUs_ != INT64_MIN;
}

void TimestampAdjuster::reset(const int64_t firstSampleTimestampUs) {
  std::lock_guard<std::mutex> lock(mutex_);
  firstSampleTimestampUs_ = firstSampleTimestampUs;
  timestampOffsetUs_ = firstSampleTimestampUs == kModeNoOffset ? 0 : INT64_MIN;
  lastUnadjustedTimestampUs_ = INT64_MIN;
}

int64_t TimestampAdjuster::adjustSampleTimestamp(const int64_t timeUs) {
  if (timeUs == INT64_MIN) {
    return INT64_MIN;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  if (timestampOffsetUs_ == INT64_MIN) {
    const int64_t desired = firstSampleTimestampUs_ == kModeShared
        ? 0
        : firstSampleTimestampUs_;
    timestampOffsetUs_ = desired - timeUs;
  }
  lastUnadjustedTimestampUs_ = timeUs;
  return timeUs + timestampOffsetUs_;
}

int64_t TimestampAdjuster::adjustTsTimestamp(const int64_t pts90Khz) {
  if (pts90Khz == INT64_MIN) {
    return INT64_MIN;
  }
  int64_t adjustedPts = pts90Khz;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (lastUnadjustedTimestampUs_ != INT64_MIN) {
      const int64_t lastPts = usToNonWrappedPts(lastUnadjustedTimestampUs_);
      const int64_t closestWrapCount =
          (lastPts + (kMaxPtsPlusOne / 2)) / kMaxPtsPlusOne;
      const int64_t ptsWrapBelow = pts90Khz + (kMaxPtsPlusOne * (closestWrapCount - 1));
      const int64_t ptsWrapAbove = pts90Khz + (kMaxPtsPlusOne * closestWrapCount);
      adjustedPts = std::llabs(ptsWrapBelow - lastPts) <
              std::llabs(ptsWrapAbove - lastPts)
          ? ptsWrapBelow
          : ptsWrapAbove;
    }
  }
  return adjustSampleTimestamp(ptsToUs(adjustedPts));
}

int64_t TimestampAdjuster::ptsToUs(const int64_t pts) {
  return static_cast<int64_t>(
      static_cast<long double>(pts) * 1'000'000.0L / 90'000.0L);
}

int64_t TimestampAdjuster::usToWrappedPts(const int64_t us) {
  return usToNonWrappedPts(us) % kMaxPtsPlusOne;
}

int64_t TimestampAdjuster::usToNonWrappedPts(const int64_t us) {
  return static_cast<int64_t>(
      static_cast<long double>(us) * 90'000.0L / 1'000'000.0L);
}

} // namespace coral
