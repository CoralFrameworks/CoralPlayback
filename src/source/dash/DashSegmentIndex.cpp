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
#include <coral/source/dash/DashSegmentIndex.h>

#include <algorithm>
#include <utility>

namespace coral {

VectorDashSegmentIndex::VectorDashSegmentIndex(std::vector<int64_t> startTimesUs,
    std::vector<int64_t> durationsUs)
    : startTimesUs_(std::move(startTimesUs)), durationsUs_(std::move(durationsUs)) {
  if (durationsUs_.size() < startTimesUs_.size()) {
    durationsUs_.resize(startTimesUs_.size(), 0);
  }
}

int VectorDashSegmentIndex::getSegmentCount() const {
  return static_cast<int>(startTimesUs_.size());
}

int VectorDashSegmentIndex::getSegmentNum(const int64_t timeUs) const {
  if (startTimesUs_.empty()) {
    return -1;
  }
  if (timeUs < startTimesUs_.front()) {
    return 0;
  }
  const auto it = std::upper_bound(startTimesUs_.begin(), startTimesUs_.end(), timeUs);
  if (it == startTimesUs_.begin()) {
    return 0;
  }
  const int index = static_cast<int>(std::distance(startTimesUs_.begin(), it)) - 1;
  if (index < 0 || index >= static_cast<int>(startTimesUs_.size())) {
    return -1;
  }
  return index;
}

int64_t VectorDashSegmentIndex::getTimeUs(const int segmentNum) const {
  if (segmentNum < 0 || segmentNum >= static_cast<int>(startTimesUs_.size())) {
    return -1;
  }
  return startTimesUs_[static_cast<size_t>(segmentNum)];
}

int64_t VectorDashSegmentIndex::getDurationUs(const int segmentNum) const {
  if (segmentNum < 0 || segmentNum >= static_cast<int>(durationsUs_.size())) {
    return -1;
  }
  return durationsUs_[static_cast<size_t>(segmentNum)];
}

} // namespace coral
