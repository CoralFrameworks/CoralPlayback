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
#ifndef CORAL_PLAYBACK_SOURCE_DASH_MEDIA_SOURCE_H
#define CORAL_PLAYBACK_SOURCE_DASH_MEDIA_SOURCE_H

#include <coral/source/ProgressiveMediaSource.h>

#include <coral/datasource/DataSource.h>

#include <memory>

namespace coral {

/**
 * Plays the single-period VOD profile of a DASH MPD.
 *
 * <p>The MPD is parsed when the source opens; the highest-bandwidth video representation is selected
 * and its initialization segment plus media segments are presented as one continuous stream. The
 * first module deliberately covers SegmentTemplate VOD: multi-period manifests, separate audio
 * renditions, SegmentList/SegmentBase and adaptive switching are the next layer.
 */
class DashMediaSource final : public ProgressiveMediaSource {
public:
  explicit DashMediaSource(const std::shared_ptr<MediaItem>& mediaItem,
      AVDataSourceFactory dataSourceFactory = nullptr,
      int64_t preferredBandwidth = 0) noexcept;

  ~DashMediaSource() override = default;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_DASH_MEDIA_SOURCE_H
