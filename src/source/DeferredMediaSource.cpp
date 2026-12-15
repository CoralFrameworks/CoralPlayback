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

#include "DeferredMediaSource.h"

#include <coral/core/event/EventLooper.h>
#include <minilog/log.h>

#include <algorithm>
#include <atomic>
#include <utility>

namespace coral {

class DeferredMediaSource::BuildLoadable final : public Loadable {
public:
  BuildLoadable(BuildFunction build, std::string name)
      : build(std::move(build)), name(std::move(name)) {}

  void cancelLoad() override { cancelled.store(true, std::memory_order_release); }

  void load() override {
    if (cancelled.load(std::memory_order_acquire)) {
      return;
    }
    source = build();
    if (source == nullptr) {
      error = "the " + name + " source could not be built";
    }
  }

  [[nodiscard]] std::string getLoadErrorMessage() const override { return error; }

  std::shared_ptr<MediaSource> source;
  std::string error;

private:
  BuildFunction build;
  std::string name;
  std::atomic<bool> cancelled{false};
};

class DeferredMediaSource::BuildCallback final : public LoaderCallback<BuildLoadable> {
public:
  explicit BuildCallback(DeferredMediaSource& owner) noexcept : owner(owner) {}

  void onLoadCompleted(BuildLoadable* loadable, int64_t, int64_t) override {
    if (owner.released_) {
      return;
    }
    owner.onBuildComplete(std::move(loadable->source));
  }

  void onLoadCanceled(BuildLoadable*, int64_t, int64_t, bool) override {}

  LoadErrorAction onLoadError(BuildLoadable* loadable, const std::string& errorMessage,
      int, int64_t, int64_t) override {
    static_cast<void>(loadable);
    if (owner.released_) {
      return LoadErrorAction::Cancel();
    }
    MINILOG_ERROR("{} source build failed: {}", owner.name_, errorMessage);
    // Do not report an empty timeline from the loader thread. `onSourceInfoRefreshed` triggers a
    // playlist refresh, and that refresh releases this very source (and this callback, which the
    // Loader holds by raw pointer) while its load task is still on the stack -- the use-after-free
    // that crashed the process for every failed HLS/DASH/Smooth manifest. The missing periods leave
    // the player buffering, and AvLivePlayer's stuck-buffering watchdog turns that into a normal
    // playback error, which the shell classifies and retries.
    return LoadErrorAction::Cancel();
  }

private:
  DeferredMediaSource& owner;
};

class DeferredMediaSource::ChildCaller final : public MediaSourceCaller {
public:
  explicit ChildCaller(std::weak_ptr<DeferredMediaSource> owner) : owner(std::move(owner)) {}

  void onSourceInfoRefreshed(const std::shared_ptr<MediaSource>&,
      const std::shared_ptr<Timeline>& timeline) override {
    if (auto source = owner.lock(); source != nullptr && source->caller_ != nullptr) {
      source->caller_->onSourceInfoRefreshed(source, timeline);
    }
  }

private:
  std::weak_ptr<DeferredMediaSource> owner;
};

DeferredMediaSource::DeferredMediaSource(std::shared_ptr<MediaItem> mediaItem,
    BuildFunction build, std::string name)
    : mediaItem_(std::move(mediaItem)), build_(std::move(build)), name_(std::move(name)) {}

DeferredMediaSource::~DeferredMediaSource() {
  if (loader_ != nullptr) {
    loader_->release();
  }
}

void DeferredMediaSource::prepareSource(const std::shared_ptr<MediaSourceCaller>& caller) {
  caller_ = caller;
  if (child_ != nullptr) {
    if (childCaller_ == nullptr) {
      childCaller_ = std::make_shared<ChildCaller>(weak_from_this());
    }
    child_->prepareSource(childCaller_);
    if (enabled_) {
      child_->enable(childCaller_);
    }
    return;
  }
  if (loader_ == nullptr) {
    startBuild();
  }
}

void DeferredMediaSource::startBuild() {
  if (released_ || build_ == nullptr) {
    return;
  }
  childCaller_ = std::make_shared<ChildCaller>(weak_from_this());
  buildCallback_ = std::make_unique<BuildCallback>(*this);
  loadable_ = std::make_shared<BuildLoadable>(build_, name_);
  loader_ = std::make_unique<Loader>(EventLooper::myLooper(), "Loader:" + name_ + " manifest");
  try {
    loader_->startLoading<BuildLoadable>(loadable_, buildCallback_.get());
  } catch (const std::exception& e) {
    MINILOG_ERROR("{} source loader could not start: {}", name_, e.what());
    if (caller_ != nullptr) {
      caller_->onSourceInfoRefreshed(shared_from_this(), nullptr);
    }
  }
}

void DeferredMediaSource::onBuildComplete(std::shared_ptr<MediaSource> child) {
  if (child == nullptr) {
    MINILOG_ERROR("{} source build produced no source", name_);
    if (caller_ != nullptr) {
      caller_->onSourceInfoRefreshed(shared_from_this(), nullptr);
    }
    return;
  }
  child_ = std::move(child);
  attachChild();
}

void DeferredMediaSource::attachChild() {
  if (child_ == nullptr || childCaller_ == nullptr) {
    return;
  }
  for (const auto& [handler, listener] : listeners_) {
    child_->addEventListener(handler, listener);
  }
  child_->prepareSource(childCaller_);
  if (enabled_) {
    child_->enable(childCaller_);
  }
}

void DeferredMediaSource::enable(const std::shared_ptr<MediaSourceCaller>&) {
  enabled_ = true;
  if (child_ != nullptr && childCaller_ != nullptr) {
    child_->enable(childCaller_);
  }
}

std::shared_ptr<MediaPeriod> DeferredMediaSource::createPeriod(MediaPeriodId id,
    const std::shared_ptr<Allocator>& allocator, const int64_t startPositionUs) {
  if (child_ == nullptr) {
    return nullptr;
  }
  return child_->createPeriod(id, allocator, startPositionUs);
}

void DeferredMediaSource::releasePeriod(const std::shared_ptr<MediaPeriod>& mediaPeriod) {
  if (child_ != nullptr) {
    child_->releasePeriod(mediaPeriod);
  }
}

void DeferredMediaSource::disable(const std::shared_ptr<MediaSourceCaller>&) {
  enabled_ = false;
  if (child_ != nullptr && childCaller_ != nullptr) {
    child_->disable(childCaller_);
  }
}

void DeferredMediaSource::releaseSource(const std::shared_ptr<MediaSourceCaller>&) {
  released_ = true;
  if (child_ != nullptr && childCaller_ != nullptr) {
    child_->releaseSource(childCaller_);
  }
  child_.reset();
  childCaller_.reset();
  if (loader_ != nullptr) {
    loader_->release();
    // Keep the loadable and callback alive until this object is destroyed. A completion callback
    // posted just before release is still allowed to run, and the Loader holds only a raw callback
    // pointer; resetting either member here would leave it dangling.
  }
  caller_.reset();
}

void DeferredMediaSource::addEventListener(const std::shared_ptr<EventHandler>& eventHandler,
    const std::shared_ptr<MediaSourceEventListener>& eventListener) {
  listeners_.emplace_back(eventHandler, eventListener);
  if (child_ != nullptr) {
    child_->addEventListener(eventHandler, eventListener);
  }
}

void DeferredMediaSource::removeEventListener(
    const std::shared_ptr<MediaSourceEventListener>& eventListener) {
  listeners_.erase(std::remove_if(listeners_.begin(), listeners_.end(),
      [&eventListener](const auto& entry) { return entry.second == eventListener; }),
      listeners_.end());
  if (child_ != nullptr) {
    child_->removeEventListener(eventListener);
  }
}

} // namespace coral
