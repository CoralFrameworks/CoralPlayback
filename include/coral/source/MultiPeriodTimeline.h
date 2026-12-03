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
#ifndef CORAL_PLAYBACK_SOURCE_MULTI_PERIOD_TIMELINE_H
#define CORAL_PLAYBACK_SOURCE_MULTI_PERIOD_TIMELINE_H

#include <coral/source/Timeline.h>

#include <memory>
#include <string>
#include <vector>

namespace coral {

/**
 * A single-window timeline with multiple periods, mirroring ExoPlayer's
 * {@code MultiPeriodTimeline}. It is the timeline a composite source builds from the timelines of
 * its child sources.
 */
class MultiPeriodTimeline final : public Timeline {
public:
  struct PeriodInfo {
    PeriodUid uid;
    int64_t durationUs = 0;
  };

  MultiPeriodTimeline(std::shared_ptr<MediaItem> mediaItem,
      std::vector<PeriodInfo> periods,
      bool isSeekable,
      bool isDynamic,
      bool isLive);

  [[nodiscard]] int getWindowCount() const override { return 1; }

  std::shared_ptr<Window>
  getWindow(int windowIndex,
      const std::shared_ptr<Window>& window,
      int64_t defaultPositionProjectionUs) override;

  [[nodiscard]] int getPeriodCount() const override {
    return static_cast<int>(periods_.size());
  }

  std::shared_ptr<Period>
  getPeriod(int periodIndex, const std::shared_ptr<Period>& period, bool setIds) override;

  int getIndexOfPeriod(const std::optional<PeriodUid>& uid) override;

  std::optional<PeriodUid> getUidOfPeriod(int periodIndex) override;

private:
  std::shared_ptr<MediaItem> mediaItem_;
  std::vector<PeriodInfo> periods_;
  bool isSeekable_;
  bool isDynamic_;
  bool isLive_;
};

} // namespace coral

#endif //CORAL_PLAYBACK_SOURCE_MULTI_PERIOD_TIMELINE_H
