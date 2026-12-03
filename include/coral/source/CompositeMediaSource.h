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
#ifndef CORAL_PLAYBACK_SOURCE_COMPOSITE_MEDIA_SOURCE_H
#define CORAL_PLAYBACK_SOURCE_COMPOSITE_MEDIA_SOURCE_H

#include <coral/source/BaseMediaSource.h>

#include <map>
#include <memory>
#include <string>

namespace coral {

/**
 * A MediaSource built from child sources, mirroring ExoPlayer's
 * {@code CompositeMediaSource}. The subclass maps child periods to composite periods and builds a
 * {@link MultiPeriodTimeline} from the timelines of the children it prepares.
 */
class CompositeMediaSource : public BaseMediaSource {
public:
  ~CompositeMediaSource() override = default;

protected:
  /**
   * Called on the playback thread when a child source refreshes its timeline.
   *
   * @param childSourceId The id passed to {@link prepareChildSource}.
   * @param mediaSource The child source.
   * @param newTimeline The refreshed child timeline.
   */
  virtual void onChildSourceInfoRefreshed(const std::string& childSourceId,
      const std::shared_ptr<MediaSource>& mediaSource,
      const std::shared_ptr<Timeline>& newTimeline) = 0;

  /** Prepares a child and starts listening for its timeline. */
  void prepareChildSource(const std::string& id, const std::shared_ptr<MediaSource>& mediaSource);

  void enableChildSource(const std::string& id);
  void disableChildSource(const std::string& id);
  void releaseChildSource(const std::string& id);

  [[nodiscard]] bool hasChildSource(const std::string& id) const;

  void prepareSourceInternal() override;
  void enableInternal() override;
  void disableInternal() override;
  void releaseSourceInternal() override;

private:
  class ChildCaller;

  struct ChildSource {
    std::shared_ptr<MediaSource> source;
    std::shared_ptr<ChildCaller> caller;
  };

  std::map<std::string, ChildSource> childSources_;
};

} // namespace coral

#endif //CORAL_PLAYBACK_SOURCE_COMPOSITE_MEDIA_SOURCE_H
