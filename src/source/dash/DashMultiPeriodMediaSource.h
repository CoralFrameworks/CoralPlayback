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
#ifndef CORAL_PLAYBACK_SOURCE_DASH_MULTI_PERIOD_MEDIA_SOURCE_H
#define CORAL_PLAYBACK_SOURCE_DASH_MULTI_PERIOD_MEDIA_SOURCE_H

#include <coral/source/CompositeMediaSource.h>

#include "DashPeriodMediaSource.h"

#include <map>
#include <memory>
#include <vector>

namespace coral {

/** A DASH source that plays one child source per MPD Period. */
class DashMultiPeriodMediaSource final : public CompositeMediaSource {
public:
  DashMultiPeriodMediaSource(std::shared_ptr<MediaItem> mediaItem,
      std::vector<std::shared_ptr<MediaSource>> periods);

  [[nodiscard]] const std::shared_ptr<MediaItem>& getMediaItem() const override {
    return mediaItem_;
  }

  std::shared_ptr<MediaPeriod> createPeriod(MediaPeriodId id,
      const std::shared_ptr<Allocator>& allocator,
      int64_t startPositionUs) override;

  void releasePeriod(const std::shared_ptr<MediaPeriod>& mediaPeriod) override;

  bool appendManifest(const DashManifest& updated);
  [[nodiscard]] size_t getLastAppendedSegmentCount() const {
    return lastAppendedSegmentCount_;
  }

protected:
  void prepareSourceInternal() override;
  void releaseSourceInternal() override;
  void onChildSourceInfoRefreshed(const std::string& childSourceId,
      const std::shared_ptr<MediaSource>& mediaSource,
      const std::shared_ptr<Timeline>& newTimeline) override;

private:
  std::shared_ptr<MediaItem> mediaItem_;
  std::vector<std::shared_ptr<MediaSource>> periods_;
  std::vector<std::shared_ptr<Timeline>> periodTimelines_;
  std::map<MediaPeriod*, std::shared_ptr<MediaSource>> activePeriods_;
  size_t lastAppendedSegmentCount_ = 0;
};

} // namespace coral

#endif //CORAL_PLAYBACK_SOURCE_DASH_MULTI_PERIOD_MEDIA_SOURCE_H
