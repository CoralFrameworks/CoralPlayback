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
#ifndef CORAL_PLAYBACK_SOURCE_HLS_CHUNK_CORE_MEDIA_SOURCE_H
#define CORAL_PLAYBACK_SOURCE_HLS_CHUNK_CORE_MEDIA_SOURCE_H

#include <coral/source/BaseMediaSource.h>
#include <coral/source/hls/HlsContentSteering.h>
#include <coral/drm/DrmSession.h>
#include <coral/drm/DrmSessionManagerProvider.h>
#include <coral/source/hls/HlsPlaylist.h>

#include <coral/datasource/DataSource.h>

#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace coral {

class HlsChunkCoreSource;
class HlsPlaylistTracker;
class HlsTimestampAdjusterProvider;

/** One HLS variant as a chunk-core representation. */
struct HlsChunkVariant final {
  std::vector<HlsSegment> segments;
  std::vector<uint8_t> initializationData;
  std::string initializationUri;
  int64_t initializationRangeStart = -1;
  int64_t initializationRangeLength = -1;
  MediaType mediaType = MediaType::kMediaTypeVideo;
  int bandwidth = 0;
  int width = 0;
  int height = 0;
  std::string codecs;
  std::string language;
  std::string playlistUrl;
  std::string pathwayId;
  std::vector<std::string> redundantPlaylistUrls;
  DrmInitData drmInitData;
};

/** A video/audio/subtitle group of HLS variants, one group per track group. */
struct HlsChunkGroup final {
  std::vector<HlsChunkVariant> variants;
  MediaType mediaType = MediaType::kMediaTypeVideo;
  std::string language;
};

/**
 * HLS VOD source backed by the new chunk core.
 *
 * <p>Enabled with `CORAL_USE_CHUNK_CORE=1`. Handles media playlists and master playlists with any
 * number of variants. ABR selection switches the active variant at a chunk boundary.
 */
class HlsChunkCoreMediaSource final : public BaseMediaSource {
public:
  HlsChunkCoreMediaSource(std::shared_ptr<MediaItem> mediaItem,
      HlsPlaylist playlist,
      AVDataSourceFactory dataSourceFactory,
      MediaType mediaType = MediaType::kMediaTypeVideo,
      std::string refreshUrl = {});
  HlsChunkCoreMediaSource(std::shared_ptr<MediaItem> mediaItem,
      HlsPlaylist playlist,
      AVDataSourceFactory dataSourceFactory,
      MediaType mediaType,
      std::string refreshUrl,
      std::shared_ptr<DrmSessionManager> drmSessionManager,
      std::shared_ptr<DrmSessionManagerProvider> drmSessionManagerProvider);
  ~HlsChunkCoreMediaSource() override;
  HlsChunkCoreMediaSource(std::shared_ptr<MediaItem> mediaItem,
      std::vector<HlsChunkVariant> variants,
      AVDataSourceFactory dataSourceFactory,
      bool isLive = false,
      int64_t startOffsetUs = 0);
  HlsChunkCoreMediaSource(std::shared_ptr<MediaItem> mediaItem,
      std::vector<HlsChunkVariant> variants,
      AVDataSourceFactory dataSourceFactory,
      bool isLive,
      int64_t startOffsetUs,
      std::shared_ptr<DrmSessionManager> drmSessionManager,
      std::shared_ptr<DrmSessionManagerProvider> drmSessionManagerProvider);
  HlsChunkCoreMediaSource(std::shared_ptr<MediaItem> mediaItem,
      std::vector<HlsChunkGroup> groups,
      AVDataSourceFactory dataSourceFactory,
      bool isLive,
      int64_t startOffsetUs,
      bool groupsTag,
      HlsContentSteering steering = {});
  HlsChunkCoreMediaSource(std::shared_ptr<MediaItem> mediaItem,
      std::vector<HlsChunkGroup> groups,
      AVDataSourceFactory dataSourceFactory,
      bool isLive,
      int64_t startOffsetUs,
      bool groupsTag,
      HlsContentSteering steering,
      std::shared_ptr<DrmSessionManager> drmSessionManager,
      std::shared_ptr<DrmSessionManagerProvider> drmSessionManagerProvider);

  [[nodiscard]] const std::shared_ptr<MediaItem>& getMediaItem() const override {
    return mediaItem_;
  }
  [[nodiscard]] const std::shared_ptr<Timeline>& getInitialTimeline() const override {
    return timeline_;
  }

  void prepareSourceInternal() override;
  void releaseSourceInternal() override;
  std::shared_ptr<MediaPeriod> createPeriod(MediaPeriodId id,
      const std::shared_ptr<Allocator>& allocator,
      int64_t startPositionUs) override;
  void releasePeriod(const std::shared_ptr<MediaPeriod>& period) override;

  [[nodiscard]] const std::vector<HlsChunkVariant>& getVariants() const { return variants_; }
  [[nodiscard]] const std::vector<HlsChunkGroup>& getGroups() const { return groups_; }
  /** Applies a content-steering pathway priority to the active chunk variant(s). */
  bool setPathwayPriority(const std::vector<std::string>& priority);
  [[nodiscard]] std::string getActivePathway() const;

private:
  void initialize(std::vector<HlsChunkVariant> variants);
  void initializeGroups(std::vector<HlsChunkGroup> groups);

  std::shared_ptr<MediaItem> mediaItem_;
  std::vector<HlsChunkVariant> variants_;
  std::vector<HlsChunkGroup> groups_;
  std::vector<std::shared_ptr<HlsChunkCoreSource>> sources_;
  std::shared_ptr<HlsTimestampAdjusterProvider> adjusterProvider_;
  /** For each flattened variant, the owning source and its variant index inside that source. */
  std::vector<size_t> variantSourceIndex_;
  std::vector<size_t> variantSourceLocalIndex_;
  std::vector<std::shared_ptr<HlsPlaylistTracker>> trackers_;
  AVDataSourceFactory dataSourceFactory_;
  bool isLive_ = false;
  int64_t startOffsetUs_ = 0;
  std::string playlistUrl_;
  std::vector<std::string> variantPlaylistUrls_;
  int64_t targetDurationUs_ = 2'000'000;
  HlsContentSteering steering_;
  std::atomic<bool> steeringStop_{false};
  std::thread steeringThread_;
  std::atomic<bool> refreshStop_{false};
  std::thread refreshThread_;
  std::shared_ptr<HlsChunkCoreSource> source_;
  std::shared_ptr<DrmSessionManager> drmSessionManager_;
  std::shared_ptr<DrmSessionManagerProvider> drmSessionManagerProvider_;
  std::shared_ptr<Timeline> timeline_;
  std::vector<std::shared_ptr<MediaPeriod>> periods_;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_HLS_CHUNK_CORE_MEDIA_SOURCE_H
