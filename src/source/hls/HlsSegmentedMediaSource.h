#ifndef CORAL_PLAYBACK_SOURCE_HLS_SEGMENTED_MEDIA_SOURCE_H
#define CORAL_PLAYBACK_SOURCE_HLS_SEGMENTED_MEDIA_SOURCE_H

#include <coral/source/BaseMediaSource.h>
#include <coral/source/ProgressiveMediaSource.h>

#include <coral/datasource/DataSource.h>

#include <memory>
#include <string>
#include <vector>

namespace coral {

/**
 * A multi-period source whose periods are the segments of one HLS media playlist.
 *
 * <p>Each segment is a complete progressive container, so it is played by a
 * {@link ProgressiveMediaSource} of its own. The player advances from one period to the next at the
 * segment boundary, which is the same ordering a playlist has and avoids concatenating transport
 * streams into one byte stream.
 */
class HlsSegmentedMediaSource final : public BaseMediaSource {
public:
  HlsSegmentedMediaSource(std::shared_ptr<MediaItem> mediaItem,
      std::vector<std::string> segmentUris,
      std::vector<int64_t> segmentDurationsUs,
      AVDataSourceFactory dataSourceFactory);

  [[nodiscard]] const std::shared_ptr<MediaItem>& getMediaItem() const override { return mediaItem_; }
  [[nodiscard]] const std::shared_ptr<Timeline>& getInitialTimeline() const override {
    return timeline_;
  }
  [[nodiscard]] bool isSingleWindow() override { return false; }

  void prepareSourceInternal() override;
  void releaseSourceInternal() override;
  std::shared_ptr<MediaPeriod> createPeriod(MediaPeriodId id,
      const std::shared_ptr<Allocator>& allocator,
      int64_t startPositionUs) override;
  void releasePeriod(const std::shared_ptr<MediaPeriod>& mediaPeriod) override;

private:
  std::shared_ptr<MediaItem> mediaItem_;
  std::vector<std::shared_ptr<ProgressiveMediaSource>> segmentSources_;
  std::shared_ptr<Timeline> timeline_;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_HLS_SEGMENTED_MEDIA_SOURCE_H
