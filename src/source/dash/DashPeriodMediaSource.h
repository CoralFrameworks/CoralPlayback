#ifndef CORAL_PLAYBACK_SOURCE_DASH_PERIOD_MEDIA_SOURCE_H
#define CORAL_PLAYBACK_SOURCE_DASH_PERIOD_MEDIA_SOURCE_H

#include <coral/drm/DrmSession.h>
#include <coral/drm/DrmSessionManagerProvider.h>

#include <coral/source/BaseMediaSource.h>
#include <coral/source/dash/DashManifest.h>

#include <coral/datasource/DataSource.h>

#include <memory>
#include <vector>

namespace coral {

class DashChunkSource;

/** A one-period DASH source backed by the shared segment sample stream wrapper. */
class DashPeriodMediaSource final : public BaseMediaSource {
public:
  DashPeriodMediaSource(std::shared_ptr<MediaItem> mediaItem,
      std::vector<DashRepresentation> representations,
      AVDataSourceFactory dataSourceFactory,
      std::shared_ptr<DrmSessionManager> drmSessionManager = nullptr,
      bool isDynamic = false,
      std::vector<DashEvent> manifestEvents = {});
  DashPeriodMediaSource(std::shared_ptr<MediaItem> mediaItem,
      std::vector<DashRepresentation> representations,
      AVDataSourceFactory dataSourceFactory,
      std::shared_ptr<DrmSessionManager> drmSessionManager,
      bool isDynamic,
      std::vector<DashEvent> manifestEvents,
      std::shared_ptr<DrmSessionManagerProvider> drmSessionManagerProvider);

  /** Builds one media period whose streams are the supplied AdaptationSet groups. */
  DashPeriodMediaSource(std::shared_ptr<MediaItem> mediaItem,
      std::vector<std::vector<DashRepresentation>> adaptationGroups,
      AVDataSourceFactory dataSourceFactory,
      std::shared_ptr<DrmSessionManager> drmSessionManager,
      bool isDynamic,
      std::vector<DashEvent> manifestEvents,
      bool adaptationGroupsTag);
  DashPeriodMediaSource(std::shared_ptr<MediaItem> mediaItem,
      std::vector<std::vector<DashRepresentation>> adaptationGroups,
      AVDataSourceFactory dataSourceFactory,
      std::shared_ptr<DrmSessionManager> drmSessionManager,
      bool isDynamic,
      std::vector<DashEvent> manifestEvents,
      bool adaptationGroupsTag,
      std::shared_ptr<DrmSessionManagerProvider> drmSessionManagerProvider);

  [[nodiscard]] const std::shared_ptr<MediaItem>& getMediaItem() const override { return mediaItem_; }
  [[nodiscard]] const std::shared_ptr<Timeline>& getInitialTimeline() const override {
    return timeline_;
  }

  void prepareSourceInternal() override;
  void releaseSourceInternal() override;
  std::shared_ptr<MediaPeriod> createPeriod(MediaPeriodId id,
      const std::shared_ptr<Allocator>& allocator,
      int64_t startPositionUs) override;
  void releasePeriod(const std::shared_ptr<MediaPeriod>& mediaPeriod) override;

  /** Appends new segments from a refreshed manifest to the active periods. */
  bool appendManifest(const DashManifest& updated);

  [[nodiscard]] size_t getLastAppendedSegmentCount() const { return lastAppendedSegmentCount_; }
  [[nodiscard]] size_t getRepresentationCount() const { return representations_.size(); }
  [[nodiscard]] size_t getSegmentCount(size_t representationIndex) const {
    return representationIndex < representations_.size()
        ? representations_[representationIndex].segmentUrls.size()
        : 0;
  }

private:
  std::shared_ptr<MediaItem> mediaItem_;
  std::vector<DashRepresentation> representations_;
  std::vector<std::vector<DashRepresentation>> adaptationGroups_;
  int64_t periodStartUs_ = 0;
  int64_t liveStartOffsetUs_ = 0;
  bool isDynamic_ = false;
  int64_t timelineDurationUs_ = 0;
  size_t lastAppendedSegmentCount_ = 0;
  AVDataSourceFactory dataSourceFactory_;
  std::shared_ptr<DrmSessionManager> drmSessionManager_;
  std::shared_ptr<DrmSessionManagerProvider> drmSessionManagerProvider_;
  std::shared_ptr<Timeline> timeline_;
  std::vector<std::shared_ptr<MediaPeriod>> periods_;
  std::vector<std::shared_ptr<DashChunkSource>> chunkSources_;
  std::vector<DashEvent> manifestEvents_;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_DASH_PERIOD_MEDIA_SOURCE_H
