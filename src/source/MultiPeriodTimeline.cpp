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
#include <coral/source/MultiPeriodTimeline.h>

#include <utility>

namespace coral {

MultiPeriodTimeline::MultiPeriodTimeline(std::shared_ptr<MediaItem> mediaItem,
    std::vector<PeriodInfo> periods,
    const bool isSeekable,
    const bool isDynamic,
    const bool isLive)
    : mediaItem_(std::move(mediaItem)),
      periods_(std::move(periods)),
      isSeekable_(isSeekable),
      isDynamic_(isDynamic),
      isLive_(isLive) {
}

std::shared_ptr<Timeline::Window>
MultiPeriodTimeline::getWindow(const int windowIndex,
    const std::shared_ptr<Window>& window,
    int64_t defaultPositionProjectionUs) {
  static_cast<void>(defaultPositionProjectionUs);
  int64_t durationUs = 0;
  for (const auto& period : periods_) {
    durationUs += period.durationUs;
  }
  window->set(Window::getSingleWindowUid(),
      mediaItem_,
      Definitions::kTimeUnset,
      Definitions::kTimeUnset,
      Definitions::kTimeUnset,
      isSeekable_,
      isDynamic_,
      isLive_,
      0,
      durationUs,
      0,
      static_cast<int>(periods_.size()) - 1,
      0);
  return window;
}

std::shared_ptr<Timeline::Period>
MultiPeriodTimeline::getPeriod(const int periodIndex,
    const std::shared_ptr<Period>& period,
    const bool setIds) {
  if (periodIndex < 0 || periodIndex >= static_cast<int>(periods_.size())) {
    return period;
  }
  int64_t positionInWindowUs = 0;
  for (int i = 0; i < periodIndex; ++i) {
    positionInWindowUs += periods_[static_cast<size_t>(i)].durationUs;
  }
  const auto uid = setIds ? std::optional<PeriodUid>(periods_[static_cast<size_t>(periodIndex)].uid)
                          : std::nullopt;
  period->set(std::nullopt, uid, 0, periods_[static_cast<size_t>(periodIndex)].durationUs,
      positionInWindowUs);
  return period;
}

int MultiPeriodTimeline::getIndexOfPeriod(const std::optional<PeriodUid>& uid) {
  if (!uid.has_value()) {
    return Definitions::kIndexUnset;
  }
  for (size_t i = 0; i < periods_.size(); ++i) {
    if (periods_[i].uid == *uid) {
      return static_cast<int>(i);
    }
  }
  return Definitions::kIndexUnset;
}

std::optional<PeriodUid> MultiPeriodTimeline::getUidOfPeriod(const int periodIndex) {
  if (periodIndex < 0 || periodIndex >= static_cast<int>(periods_.size())) {
    return std::nullopt;
  }
  return periods_[static_cast<size_t>(periodIndex)].uid;
}

} // namespace coral
