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
#ifndef CORAL_PLAYBACK_SOURCE_DEFERRED_MEDIA_SOURCE_H
#define CORAL_PLAYBACK_SOURCE_DEFERRED_MEDIA_SOURCE_H

#include <coral/source/MediaSource.h>
#include <coral/upstream/Loader.h>

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace coral {

/**
 * A media source whose concrete source is built on the loader thread.
 *
 * <p>HLS and DASH have to read a manifest before they can report a timeline. A factory that performs
 * that read in `createMediaSource()` blocks the player's playback thread, and therefore the caller
 * of `prepare()`, for as long as the network takes. This wrapper keeps the factory synchronous but
 * moves the read into `prepareSource()`, which runs on a background `Loader` and delivers the child
 * timeline on the playback thread when it is ready.
 *
 * <p>The child source owns the real periods and the real event listeners. The wrapper only forwards
 * the MediaSource contract, including a late `enable()` that arrives while the build is in flight.
 */
class DeferredMediaSource final : public MediaSource,
                                  public std::enable_shared_from_this<DeferredMediaSource> {
public:
  using BuildFunction = std::function<std::shared_ptr<MediaSource>()>;

  DeferredMediaSource(std::shared_ptr<MediaItem> mediaItem, BuildFunction build, std::string name);
  ~DeferredMediaSource() override;

  [[nodiscard]] const std::shared_ptr<MediaItem>& getMediaItem() const override {
    return mediaItem_;
  }

  void prepareSource(const std::shared_ptr<MediaSourceCaller>& caller) override;
  void enable(const std::shared_ptr<MediaSourceCaller>& caller) override;
  std::shared_ptr<MediaPeriod> createPeriod(MediaPeriodId id,
      const std::shared_ptr<Allocator>& allocator, int64_t startPositionUs) override;
  void releasePeriod(const std::shared_ptr<MediaPeriod>& mediaPeriod) override;
  void disable(const std::shared_ptr<MediaSourceCaller>& caller) override;
  void releaseSource(const std::shared_ptr<MediaSourceCaller>& caller) override;

  void addEventListener(const std::shared_ptr<EventHandler>& eventHandler,
      const std::shared_ptr<MediaSourceEventListener>& eventListener) override;
  void removeEventListener(
      const std::shared_ptr<MediaSourceEventListener>& eventListener) override;

private:
  class BuildLoadable;
  class BuildCallback;
  class ChildCaller;

  void startBuild();
  void onBuildComplete(std::shared_ptr<MediaSource> child);
  void attachChild();

  std::shared_ptr<MediaItem> mediaItem_;
  BuildFunction build_;
  std::string name_;
  std::shared_ptr<MediaSourceCaller> caller_;
  std::shared_ptr<ChildCaller> childCaller_;
  std::shared_ptr<MediaSource> child_;
  std::unique_ptr<Loader> loader_;
  std::unique_ptr<BuildCallback> buildCallback_;
  std::shared_ptr<BuildLoadable> loadable_;
  bool enabled_ = false;
  bool released_ = false;
  std::vector<std::pair<std::shared_ptr<EventHandler>,
      std::shared_ptr<MediaSourceEventListener>>> listeners_;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_DEFERRED_MEDIA_SOURCE_H
