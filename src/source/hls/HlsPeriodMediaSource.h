#ifndef CORAL_PLAYBACK_SOURCE_HLS_PERIOD_MEDIA_SOURCE_H
#define CORAL_PLAYBACK_SOURCE_HLS_PERIOD_MEDIA_SOURCE_H

#include <coral/drm/DrmSession.h>

#include <coral/source/BaseMediaSource.h>

#include <coral/source/hls/HlsPlaylist.h>

#include "HlsSampleStreamWrapper.h"

#include <coral/datasource/DataSource.h>

#include <memory>
#include <string>
#include <vector>

namespace coral {

/** A source with one HlsSampleStreamWrapper period, the ExoPlayer-shaped HLS source. */
class HlsPeriodMediaSource final : public BaseMediaSource {
public:
  HlsPeriodMediaSource(std::shared_ptr<MediaItem> mediaItem,
      std::vector<SegmentVariant> variants,
      AVDataSourceFactory dataSourceFactory,
      std::shared_ptr<DrmSessionManager> drmSessionManager = nullptr);

  HlsPeriodMediaSource(std::shared_ptr<MediaItem> mediaItem,
      std::vector<HlsSegment> segments,
      std::string initializationUri,
      AVDataSourceFactory dataSourceFactory,
      std::shared_ptr<DrmSessionManager> drmSessionManager = nullptr,
      int64_t initializationRangeStart = -1,
      int64_t initializationRangeLength = -1,
      std::string language = {},
      bool live = false,
      int64_t targetDurationUs = 0,
      std::string playlistUrl = {});

  [[nodiscard]] const std::shared_ptr<MediaItem>& getMediaItem() const override { return mediaItem_; }
  [[nodiscard]] const std::shared_ptr<Timeline>& getInitialTimeline() const override {
    return timeline_;
  }

  /** Extends the live DVR window after a media period appended segments. */
  void updateLiveTimeline(int64_t durationUs);

  void prepareSourceInternal() override;
  void releaseSourceInternal() override;
  std::shared_ptr<MediaPeriod> createPeriod(MediaPeriodId id,
      const std::shared_ptr<Allocator>& allocator,
      int64_t startPositionUs) override;
  void releasePeriod(const std::shared_ptr<MediaPeriod>& mediaPeriod) override;

private:
  std::shared_ptr<MediaItem> mediaItem_;
  std::vector<SegmentVariant> variants_;
  AVDataSourceFactory dataSourceFactory_;
  std::shared_ptr<DrmSessionManager> drmSessionManager_;
  std::shared_ptr<Timeline> timeline_;
  bool isLive_ = false;
  int64_t targetDurationUs_ = 0;
  int64_t timelineDurationUs_ = -1;
  std::vector<std::shared_ptr<MediaPeriod>> periods_;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_HLS_PERIOD_MEDIA_SOURCE_H
