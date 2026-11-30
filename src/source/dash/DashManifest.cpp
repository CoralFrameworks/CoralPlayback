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
#include <coral/source/dash/DashManifest.h>

#include <algorithm>

namespace coral {

size_t DashManifest::trimToAvailabilityWindow(const int64_t nowMs) {
  const auto window = getAvailabilityWindow(nowMs);
  if (!window.has_value()) {
    return 0;
  }
  size_t removed = 0;
  for (auto& representation : representations) {
    if (representation.segmentStartTimesUs.size() != representation.segmentUrls.size()) {
      continue;
    }
    size_t first = 0;
    while (first < representation.segmentStartTimesUs.size() &&
           representation.segmentStartTimesUs[first] < window->startUs) {
      ++first;
    }
    if (first == 0) {
      continue;
    }
    removed += first;
    representation.segmentUrls.erase(representation.segmentUrls.begin(),
        representation.segmentUrls.begin() + static_cast<std::ptrdiff_t>(first));
    if (representation.segmentDurationsUs.size() >= first) {
      representation.segmentDurationsUs.erase(representation.segmentDurationsUs.begin(),
          representation.segmentDurationsUs.begin() + static_cast<std::ptrdiff_t>(first));
    }
    representation.segmentStartTimesUs.erase(representation.segmentStartTimesUs.begin(),
        representation.segmentStartTimesUs.begin() + static_cast<std::ptrdiff_t>(first));
    if (representation.segmentRangeStarts.size() >= first) {
      representation.segmentRangeStarts.erase(representation.segmentRangeStarts.begin(),
          representation.segmentRangeStarts.begin() + static_cast<std::ptrdiff_t>(first));
      representation.segmentRangeLengths.erase(representation.segmentRangeLengths.begin(),
          representation.segmentRangeLengths.begin() + static_cast<std::ptrdiff_t>(first));
    }
    representation.segmentCount = static_cast<int64_t>(representation.segmentUrls.size());
  }
  return removed;
}
bool DashManifest::mergeFrom(const DashManifest& updated) {
  bool changed = false;
  if (publishTimeMs != updated.publishTimeMs) {
    publishTimeMs = updated.publishTimeMs;
    changed = true;
  }
  durationUs = updated.durationUs;
  dynamic = updated.dynamic;
  availabilityStartTimeMs = updated.availabilityStartTimeMs;
  availabilityEndTimeMs = updated.availabilityEndTimeMs;
  minimumUpdatePeriodUs = updated.minimumUpdatePeriodUs;
  timeShiftBufferDepthUs = updated.timeShiftBufferDepthUs;
  suggestedPresentationDelayUs = updated.suggestedPresentationDelayUs;
  utcTimingSchemeIdUri = updated.utcTimingSchemeIdUri;
  utcTimingValue = updated.utcTimingValue;
  utcTimingOffsetMs = updated.utcTimingOffsetMs;
  utcTimingResolved = updated.utcTimingResolved;

  for (const auto& updatedRepresentation : updated.representations) {
    auto existing = std::find_if(representations.begin(), representations.end(),
        [&updatedRepresentation](const DashRepresentation& representation) {
          return representation.id == updatedRepresentation.id &&
                 representation.periodStartUs == updatedRepresentation.periodStartUs;
        });
    if (existing == representations.end()) {
      representations.push_back(updatedRepresentation);
      changed = true;
      continue;
    }
    const size_t oldSegmentCount = existing->segmentUrls.size();
    for (size_t i = 0; i < updatedRepresentation.segmentUrls.size(); ++i) {
      const std::string& url = updatedRepresentation.segmentUrls[i];
      if (std::find(existing->segmentUrls.begin(), existing->segmentUrls.end(), url) !=
          existing->segmentUrls.end()) {
        continue;
      }
      existing->segmentUrls.push_back(url);
      if (i < updatedRepresentation.segmentDurationsUs.size()) {
        existing->segmentDurationsUs.push_back(updatedRepresentation.segmentDurationsUs[i]);
      }
      if (i < updatedRepresentation.segmentStartTimesUs.size()) {
        existing->segmentStartTimesUs.push_back(updatedRepresentation.segmentStartTimesUs[i]);
      }
      changed = true;
    }
    if (existing->segmentUrls.size() != oldSegmentCount) {
      existing->segmentCount = static_cast<int64_t>(existing->segmentUrls.size());
    }
  }
  const size_t oldSize = representations.size();
  representations.erase(std::remove_if(representations.begin(), representations.end(),
      [&updated](const DashRepresentation& representation) {
        return std::none_of(updated.representations.begin(), updated.representations.end(),
            [&representation](const DashRepresentation& current) {
              return current.id == representation.id &&
                     current.periodStartUs == representation.periodStartUs;
            });
      }), representations.end());
  if (representations.size() != oldSize) {
    changed = true;
  }
  return changed;
}

} // namespace coral
