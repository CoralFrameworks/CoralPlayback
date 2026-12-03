#include <coral/source/MediaItem.h>

#include "source/dash/DashPeriodMediaSource.h"

#include <coral/datasource/DataSource.h>

#include <gtest/gtest.h>

namespace coral {
namespace {

TEST(DashPeriodAppendTest, ExtendsDynamicTimelineWhenSegmentsAppend) {
  class Caller final : public MediaSourceCaller {
  public:
    void onSourceInfoRefreshed(const std::shared_ptr<MediaSource>&,
        const std::shared_ptr<Timeline>& refreshed) override {
      timeline = refreshed;
    }
    std::shared_ptr<Timeline> timeline;
  };

  auto item = MediaItem::fromUrl("https://example.test/live.mpd");
  DashRepresentation representation;
  representation.id = "v";
  representation.mimeType = "video/mp4";
  representation.segmentUrls = {"a.m4s"};
  representation.segmentDurationsUs = {2'000'000};
  auto source = std::make_shared<DashPeriodMediaSource>(
      item, std::vector<DashRepresentation>{representation}, createDefaultDataSourceFactory(),
      nullptr, true);
  auto caller = std::make_shared<Caller>();
  source->prepareSource(caller);
  auto window = std::make_shared<Timeline::Window>();
  caller->timeline->getWindow(0, window, 0);
  EXPECT_EQ(window->durationUs, 6'000'000);
  EXPECT_TRUE(window->isDynamic);

  DashManifest updated;
  DashRepresentation updatedRepresentation = representation;
  updatedRepresentation.segmentUrls.push_back("b.m4s");
  updatedRepresentation.segmentDurationsUs.push_back(2'000'000);
  updated.representations.push_back(updatedRepresentation);
  EXPECT_TRUE(source->appendManifest(updated));
  caller->timeline->getWindow(0, window, 0);
  EXPECT_EQ(window->durationUs, 8'000'000);
  EXPECT_TRUE(window->isSeekable);
}

TEST(DashPeriodAppendTest, AppendsNewSegmentsToRepresentation) {
  auto item = MediaItem::fromUrl("https://example.test/live.mpd");
  DashRepresentation representation;
  representation.id = "v";
  representation.mimeType = "video/mp4";
  representation.segmentUrls = {"a.m4s"};
  representation.segmentDurationsUs = {2'000'000};

  DashPeriodMediaSource source(
      item, {representation}, createDefaultDataSourceFactory());

  DashManifest updated;
  DashRepresentation updatedRepresentation = representation;
  updatedRepresentation.segmentUrls.push_back("b.m4s");
  updatedRepresentation.segmentDurationsUs.push_back(2'000'000);
  updated.representations.push_back(updatedRepresentation);

  EXPECT_TRUE(source.appendManifest(updated));
  ASSERT_EQ(source.getRepresentationCount(), 1U);
  EXPECT_EQ(source.getSegmentCount(0), 2U);
  EXPECT_EQ(source.getLastAppendedSegmentCount(), 1U);
  EXPECT_FALSE(source.appendManifest(updated));
}

} // namespace
} // namespace coral
