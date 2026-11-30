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
#include "DashMultiPeriodMediaSource.h"

#include <coral/source/MultiPeriodTimeline.h>

#include <utility>

namespace coral {

DashMultiPeriodMediaSource::DashMultiPeriodMediaSource(
    std::shared_ptr<MediaItem> mediaItem,
    std::vector<std::shared_ptr<MediaSource>> periods)
    : mediaItem_(std::move(mediaItem)), periods_(std::move(periods)) {
  periodTimelines_.resize(periods_.size());
}

void DashMultiPeriodMediaSource::prepareSourceInternal() {
  CompositeMediaSource::prepareSourceInternal();
  for (size_t i = 0; i < periods_.size(); ++i) {
    prepareChildSource("period-" + std::to_string(i), periods_[i]);
  }
}

void DashMultiPeriodMediaSource::releaseSourceInternal() {
  CompositeMediaSource::releaseSourceInternal();
  activePeriods_.clear();
  periodTimelines_.clear();
}

void DashMultiPeriodMediaSource::onChildSourceInfoRefreshed(
    const std::string& childSourceId,
    const std::shared_ptr<MediaSource>& mediaSource,
    const std::shared_ptr<Timeline>& newTimeline) {
  static_cast<void>(mediaSource);
  const std::string prefix = "period-";
  if (childSourceId.rfind(prefix, 0) != 0) {
    return;
  }
  const size_t index = static_cast<size_t>(std::stoi(childSourceId.substr(prefix.size())));
  if (index >= periodTimelines_.size()) {
    return;
  }
  periodTimelines_[index] = newTimeline;
  for (const auto& timeline : periodTimelines_) {
    if (timeline == nullptr) {
      return;
    }
  }

  std::vector<MultiPeriodTimeline::PeriodInfo> periods;
  periods.reserve(periodTimelines_.size());
  for (size_t i = 0; i < periodTimelines_.size(); ++i) {
    auto window = std::make_shared<Timeline::Window>();
    periodTimelines_[i]->getWindow(0, window, 0);
    periods.push_back(MultiPeriodTimeline::PeriodInfo{
        PeriodUid("period-" + std::to_string(i)), window->durationUs});
  }
  refreshSourceInfo(std::make_shared<MultiPeriodTimeline>(
      mediaItem_, std::move(periods), true, false, false));
}

bool DashMultiPeriodMediaSource::appendManifest(const DashManifest& updated) {
  lastAppendedSegmentCount_ = 0;
  bool changed = false;
  for (const auto& period : periods_) {
    if (auto dashPeriod = std::dynamic_pointer_cast<DashPeriodMediaSource>(period);
        dashPeriod != nullptr && dashPeriod->appendManifest(updated)) {
      changed = true;
      lastAppendedSegmentCount_ += dashPeriod->getLastAppendedSegmentCount();
    }
  }
  return changed;
}
std::shared_ptr<MediaPeriod> DashMultiPeriodMediaSource::createPeriod(MediaPeriodId id,
    const std::shared_ptr<Allocator>& allocator,
    const int64_t startPositionUs) {
  const std::string& uid = id.periodUid().id();
  const std::string prefix = "period-";
  if (uid.rfind(prefix, 0) != 0) {
    return nullptr;
  }
  const size_t index = static_cast<size_t>(std::stoi(uid.substr(prefix.size())));
  if (index >= periods_.size()) {
    return nullptr;
  }
  auto period = periods_[index]->createPeriod(id, allocator, startPositionUs);
  if (period != nullptr) {
    activePeriods_.emplace(period.get(), periods_[index]);
  }
  return period;
}

void DashMultiPeriodMediaSource::releasePeriod(
    const std::shared_ptr<MediaPeriod>& mediaPeriod) {
  const auto entry = activePeriods_.find(mediaPeriod.get());
  if (entry == activePeriods_.end()) {
    return;
  }
  entry->second->releasePeriod(mediaPeriod);
  activePeriods_.erase(entry);
}

} // namespace coral
