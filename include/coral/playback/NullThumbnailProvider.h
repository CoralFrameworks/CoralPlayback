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

#ifndef CORAL_PLAYBACK_NULL_THUMBNAIL_PROVIDER_H
#define CORAL_PLAYBACK_NULL_THUMBNAIL_PROVIDER_H

#include <coral/playback/Thumbnail.h>

#include <memory>

namespace coral {

/**
 * The provider of a build that has no thumbnail decoder: it never reads the media and never produces a
 * frame.
 *
 * <p>This is the empty implementation {@link ThumbnailProvider::create} returns when neither a platform
 * thumbnail service nor the FFmpeg fallback was compiled in. A request still completes, with an empty
 * {@link Thumbnail} that carries the requested position, so a caller's callback runs and the request is
 * not left waiting forever. A host that wants to tell the state apart can test the returned frame for
 * null, or ask the FFmpeg provider whether it is available.
 */
class NullThumbnailProvider final : public ThumbnailProvider {
public:
  static std::shared_ptr<NullThumbnailProvider> create();

  ~NullThumbnailProvider() override;

  NullThumbnailProvider(const NullThumbnailProvider&) = delete;
  NullThumbnailProvider& operator=(const NullThumbnailProvider&) = delete;

  void requestThumbnail(int64_t positionUs, Callback callback) override;

private:
  NullThumbnailProvider() = default;
};

} // namespace coral

#endif // CORAL_PLAYBACK_NULL_THUMBNAIL_PROVIDER_H
