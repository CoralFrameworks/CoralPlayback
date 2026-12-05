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

#ifndef CORAL_PLAYBACK_FALLBACK_THUMBNAIL_PROVIDER_H
#define CORAL_PLAYBACK_FALLBACK_THUMBNAIL_PROVIDER_H

#include <coral/playback/Thumbnail.h>

#include <memory>

namespace coral {

/**
 * A provider that asks a primary provider first and, when it produces no frame, asks a fallback for
 * the same position.
 *
 * <p>The platform thumbnail services answer a request for a container or codec they do not support
 * with an empty {@link Thumbnail} rather than an error. This decorator turns that into a fallback:
 * {@link ThumbnailProvider::create} installs it with the platform provider as the primary and the
 * FFmpeg provider as the fallback, so a file the platform cannot read is still previewed.
 *
 * <p>The callback runs once, on whichever thread the provider that produced the frame chose. A
 * request is coalesced by the underlying providers exactly as it would be without the decorator. The
 * first request the primary completes without a frame marks the media as unreadable by it, and later
 * requests go straight to the fallback: a container or codec the platform cannot decode does not make
 * every seek-preview position retry the platform service.
 */
class FallbackThumbnailProvider final : public ThumbnailProvider {
public:
  /**
   * Creates the decorator.
   *
   * <p>A null primary makes the fallback the result, and a null fallback makes the primary the
   * result, so a caller does not have to special-case the pair. Both null returns null. The result is
   * typed as {@link ThumbnailProvider} because it may be one of the two providers rather than this
   * decorator.
   */
  static std::shared_ptr<ThumbnailProvider>
  create(std::shared_ptr<ThumbnailProvider> primary, std::shared_ptr<ThumbnailProvider> fallback);

  ~FallbackThumbnailProvider() override;

  FallbackThumbnailProvider(const FallbackThumbnailProvider&) = delete;
  FallbackThumbnailProvider& operator=(const FallbackThumbnailProvider&) = delete;

  void requestThumbnail(int64_t positionUs, Callback callback) override;

  void prefetch(int64_t positionUs) override;

  void cancelPrefetch() override;

  void cancel() override;

private:
  FallbackThumbnailProvider(std::shared_ptr<ThumbnailProvider> primary, std::shared_ptr<ThumbnailProvider> fallback);

  struct State;
  std::shared_ptr<State> mState;
};

} // namespace coral

#endif // CORAL_PLAYBACK_FALLBACK_THUMBNAIL_PROVIDER_H
