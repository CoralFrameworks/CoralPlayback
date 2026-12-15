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

#include <coral/playback/FallbackThumbnailProvider.h>

#include <atomic>
#include <utility>

namespace coral {

struct FallbackThumbnailProvider::State : public std::enable_shared_from_this<State> {
  State(std::shared_ptr<ThumbnailProvider> primaryProvider,
    std::shared_ptr<ThumbnailProvider> fallbackProvider)
    : primary(std::move(primaryProvider)), fallback(std::move(fallbackProvider)) {
  }

  void request(const int64_t positionUs, Callback callback) {
    auto self = shared_from_this();
    if (fallbackOnly.load(std::memory_order_acquire)) {
      fallback->requestThumbnail(positionUs, std::move(callback));
      return;
    }
    primary->requestThumbnail(
      positionUs, [self, positionUs, callback = std::move(callback)](Thumbnail thumbnail) mutable {
        if (thumbnail.frame != nullptr) {
          if (callback) {
            callback(std::move(thumbnail));
          }
          return;
        }
        // The platform provider reports an unsupported container or codec by completing with an empty
        // thumbnail. The same position is requested from the FFmpeg fallback, and the platform is not
        // asked again for this media.
        self->fallbackOnly.store(true, std::memory_order_release);
        self->fallback->requestThumbnail(positionUs, std::move(callback));
      });
  }

  const std::shared_ptr<ThumbnailProvider> primary;
  const std::shared_ptr<ThumbnailProvider> fallback;
  std::atomic<bool> fallbackOnly{ false };
};

FallbackThumbnailProvider::FallbackThumbnailProvider(std::shared_ptr<ThumbnailProvider> primary,
  std::shared_ptr<ThumbnailProvider> fallback)
  : mState(std::make_shared<State>(std::move(primary), std::move(fallback))) {
}

std::shared_ptr<ThumbnailProvider>
FallbackThumbnailProvider::create(std::shared_ptr<ThumbnailProvider> primary,
  std::shared_ptr<ThumbnailProvider> fallback) {
  if (primary == nullptr) {
    return fallback;
  }
  if (fallback == nullptr) {
    return primary;
  }
  return std::shared_ptr<FallbackThumbnailProvider>(
    new FallbackThumbnailProvider(std::move(primary), std::move(fallback)));
}

FallbackThumbnailProvider::~FallbackThumbnailProvider() = default;

void FallbackThumbnailProvider::requestThumbnail(const int64_t positionUs, Callback callback) {
  mState->request(positionUs, std::move(callback));
}

void FallbackThumbnailProvider::prefetch(const int64_t positionUs) {
  if (mState->primary != nullptr) {
    mState->primary->prefetch(positionUs);
  }
  if (mState->fallback != nullptr) {
    mState->fallback->prefetch(positionUs);
  }
}

void FallbackThumbnailProvider::cancelPrefetch() {
  if (mState->primary != nullptr) {
    mState->primary->cancelPrefetch();
  }
  if (mState->fallback != nullptr) {
    mState->fallback->cancelPrefetch();
  }
}

void FallbackThumbnailProvider::cancel() {
  if (mState->primary != nullptr) {
    mState->primary->cancel();
  }
  if (mState->fallback != nullptr) {
    mState->fallback->cancel();
  }
}

} // namespace coral
