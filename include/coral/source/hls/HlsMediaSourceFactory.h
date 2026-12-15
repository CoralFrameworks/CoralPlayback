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
#ifndef CORAL_PLAYBACK_SOURCE_HLS_MEDIA_SOURCE_FACTORY_H
#define CORAL_PLAYBACK_SOURCE_HLS_MEDIA_SOURCE_FACTORY_H

#include <coral/drm/DrmSession.h>
#include <coral/drm/DrmSessionManagerProvider.h>

#include <coral/source/MediaSourceFactory.h>

#include <coral/datasource/DataSource.h>

#include <memory>

namespace coral {

/** Creates an {@link HlsMediaSource} for every media item whose url is an HLS playlist. */
class HlsMediaSourceFactory final : public MediaSourceFactory {
public:
  explicit HlsMediaSourceFactory(
      AVDataSourceFactory dataSourceFactory = nullptr,
      int64_t preferredBandwidth = 0,
      std::shared_ptr<DrmSessionManager> drmSessionManager = nullptr) noexcept;
  HlsMediaSourceFactory(AVDataSourceFactory dataSourceFactory,
      int64_t preferredBandwidth,
      std::shared_ptr<DrmSessionManager> drmSessionManager,
      std::shared_ptr<DrmSessionManagerProvider> drmSessionManagerProvider) noexcept;

  std::shared_ptr<MediaSource>
  createMediaSource(const std::shared_ptr<MediaItem>& mediaItem) override;

private:
  AVDataSourceFactory dataSourceFactory;
  int64_t preferredBandwidth;
  std::shared_ptr<DrmSessionManager> drmSessionManager;
  std::shared_ptr<DrmSessionManagerProvider> drmSessionManagerProvider;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_HLS_MEDIA_SOURCE_FACTORY_H
