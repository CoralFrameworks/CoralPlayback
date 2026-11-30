#include <coral/source/MediaItem.h>
#include <coral/source/MultiPeriodTimeline.h>
#include <coral/source/Timeline.h>

#include <gtest/gtest.h>

namespace coral {
namespace {

TEST(MultiPeriodTimelineTest, ExposesPeriodsInOneWindow) {
  auto item = MediaItem::fromUrl("https://example.test/media.mpd");
  MultiPeriodTimeline timeline(item,
      {{PeriodUid("p0"), 2'000'000}, {PeriodUid("p1"), 3'000'000}},
      true, false, false);

  EXPECT_EQ(timeline.getWindowCount(), 1);
  EXPECT_EQ(timeline.getPeriodCount(), 2);

  auto window = std::make_shared<Timeline::Window>();
  timeline.getWindow(0, window, 0);
  EXPECT_EQ(window->firstPeriodIndex, 0);
  EXPECT_EQ(window->lastPeriodIndex, 1);
  EXPECT_EQ(window->durationUs, 5'000'000);

  auto period = std::make_shared<Timeline::Period>();
  timeline.getPeriod(1, period, true);
  EXPECT_EQ(period->durationUs, 3'000'000);
  EXPECT_EQ(period->positionInWindowUs, 2'000'000);

  EXPECT_EQ(timeline.getIndexOfPeriod(PeriodUid("p1")), 1);
  EXPECT_EQ(timeline.getUidOfPeriod(0)->id(), "p0");

  auto window2 = std::make_shared<Timeline::Window>();
  auto period2 = std::make_shared<Timeline::Period>();
  const auto position = timeline.getPeriodPosition(window2, period2, 0, 4'000'000);
  EXPECT_EQ(position.first.id(), "p1");
  EXPECT_EQ(position.second, 2'000'000);
}

} // namespace
} // namespace coral
