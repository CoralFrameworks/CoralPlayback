#ifndef CORAL_PLAYBACK_SOURCE_HLS_SEGMENTED_TIMELINE_H
#define CORAL_PLAYBACK_SOURCE_HLS_SEGMENTED_TIMELINE_H

#include <coral/source/Timeline.h>

#include <memory>
#include <vector>

namespace coral {

/** A timeline with one window and one period per HLS media segment. */
class HlsSegmentedTimeline final : public Timeline {
public:
  HlsSegmentedTimeline(std::vector<int64_t> durationsUs,
      const std::shared_ptr<MediaItem>& mediaItem);

  [[nodiscard]] int getWindowCount() const override;
  [[nodiscard]] int getPeriodCount() const override;

  std::shared_ptr<Window>
  getWindow(int windowIndex, const std::shared_ptr<Window>& window,
      int64_t defaultPositionProjectionUs) override;

  std::shared_ptr<Period>
  getPeriod(int periodIndex, const std::shared_ptr<Period>& period, bool setIds) override;

  int getIndexOfPeriod(const std::optional<PeriodUid>& uid) override;
  std::optional<PeriodUid> getUidOfPeriod(int periodIndex) override;

  [[nodiscard]] int64_t getDurationUs() const;

private:
  static PeriodUid uidFor(int index);

  std::vector<int64_t> durationsUs_;
  std::shared_ptr<MediaItem> mediaItem;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_HLS_SEGMENTED_TIMELINE_H
