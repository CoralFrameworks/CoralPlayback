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
#ifndef CORAL_PLAYBACK_SOURCE_DASH_LIVE_MEDIA_SOURCE_H
#define CORAL_PLAYBACK_SOURCE_DASH_LIVE_MEDIA_SOURCE_H

#include <coral/source/CompositeMediaSource.h>
#include <coral/source/dash/DashManifest.h>
#include <coral/source/dash/DashManifestLoader.h>

#include "DashMultiPeriodMediaSource.h"
#include "DashPeriodMediaSource.h"

#include <map>
#include <memory>
#include <vector>

namespace coral {

/** A single-period dynamic DASH source that reloads its MPD when it is due. */
class DashLiveMediaSource final : public CompositeMediaSource {
public:
  DashLiveMediaSource(std::shared_ptr<MediaItem> mediaItem,
      std::string manifestUrl,
      AVDataSourceFactory dataSourceFactory,
      std::shared_ptr<DrmSessionManager> drmSessionManager = nullptr);

  [[nodiscard]] const std::shared_ptr<MediaItem>& getMediaItem() const override {
    return mediaItem_;
  }

  std::shared_ptr<MediaPeriod> createPeriod(MediaPeriodId id,
      const std::shared_ptr<Allocator>& allocator,
      int64_t startPositionUs) override;
  void releasePeriod(const std::shared_ptr<MediaPeriod>& mediaPeriod) override;

  [[nodiscard]] bool isDynamic() const { return manifest_.dynamic; }
  [[nodiscard]] size_t getRefreshCount() const { return refreshCount_; }
  [[nodiscard]] size_t getRefreshFailureCount() const { return refreshFailureCount_; }
  [[nodiscard]] size_t getAppendedSegmentCount() const { return appendedSegmentCount_; }
  [[nodiscard]] int64_t getRefreshIntervalUs() const {
    return manifest_.minimumUpdatePeriodUs > 0 ? manifest_.minimumUpdatePeriodUs : 1'000'000;
  }

  /** Reloads the MPD if minimumUpdatePeriod has elapsed. */
  bool refreshIfNeeded();

protected:
  void prepareSourceInternal() override;
  void releaseSourceInternal() override;
  std::shared_ptr<MediaSource> createChildSource();

  void onChildSourceInfoRefreshed(const std::string& childSourceId,
      const std::shared_ptr<MediaSource>& mediaSource,
      const std::shared_ptr<Timeline>& newTimeline) override;

private:
  std::shared_ptr<MediaItem> mediaItem_;
  std::string manifestUrl_;
  AVDataSourceFactory dataSourceFactory_;
  std::shared_ptr<DrmSessionManager> drmSessionManager_;
  DashManifestLoader loader_;
  DashManifest manifest_;
  std::shared_ptr<MediaSource> child_;
  std::vector<std::shared_ptr<DashPeriodMediaSource>> livePeriodChildren_;
  std::vector<int64_t> periodStarts_;
  int64_t lastRefreshMs_ = 0;
  int64_t utcTimingOffsetMs_ = 0;
  size_t refreshCount_ = 0;
  size_t refreshFailureCount_ = 0;
  int64_t nextRefreshMs_ = 0;
  size_t appendedSegmentCount_ = 0;
  std::map<MediaPeriod*, std::shared_ptr<MediaPeriod>> childPeriods_;
};

} // namespace coral

#endif //CORAL_PLAYBACK_SOURCE_DASH_LIVE_MEDIA_SOURCE_H
