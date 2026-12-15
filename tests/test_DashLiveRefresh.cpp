#include <coral/source/MediaItem.h>
#include <coral/source/MediaSource.h>

#include "source/dash/DashLiveMediaSource.h"

#include <coral/datasource/DataSource.h>

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

namespace coral {
namespace {

class Caller final : public MediaSourceCaller {
public:
  void onSourceInfoRefreshed(const std::shared_ptr<MediaSource>& source,
      const std::shared_ptr<Timeline>& timeline) override {
    static_cast<void>(source);
    this->timeline = timeline;
  }

  std::shared_ptr<Timeline> timeline;
};

std::string manifestText(const std::string& publishTime, const std::string& extraSegment) {
  return "<MPD type=\"dynamic\" minimumUpdatePeriod=\"PT1S\""
         " availabilityStartTime=\"2024-01-01T00:00:00Z\""
         " publishTime=\"" + publishTime + "\"><Period>"
         "<AdaptationSet mimeType=\"video/mp4\"><Representation id=\"v\">"
         "<SegmentList timescale=\"1000\" duration=\"2000\">"
         "<SegmentURL media=\"s-0.m4s\"/>" + extraSegment +
         "</SegmentList></Representation></AdaptationSet></Period></MPD>";
}

TEST(DashLiveRefreshTest, MergesAndAppendsAfterUpdatePeriod) {
  const auto path = std::filesystem::temp_directory_path() / "coral_dash_live_refresh.mpd";
  {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << manifestText("2024-01-01T00:00:00Z", "");
  }
  auto caller = std::make_shared<Caller>();
  auto source = std::make_shared<DashLiveMediaSource>(MediaItem::fromUrl(path.string()),
      path.string(), createDefaultDataSourceFactory());
  source->prepareSource(caller);
  ASSERT_TRUE(caller->timeline != nullptr);

  {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << manifestText("2024-01-01T00:00:01Z", "<SegmentURL media=\"s-1.m4s\"/>");
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(1100));
  EXPECT_TRUE(source->refreshIfNeeded());
  EXPECT_EQ(source->getRefreshCount(), 1U);
  EXPECT_EQ(source->getAppendedSegmentCount(), 1U);

  {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << "not an mpd";
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(1100));
  EXPECT_FALSE(source->refreshIfNeeded());
  EXPECT_EQ(source->getRefreshFailureCount(), 1U);
  source->releaseSource(caller);
  std::filesystem::remove(path);
}

TEST(DashLiveRefreshTest, RefreshesMultiPeriodChildren) {
  const auto path = std::filesystem::temp_directory_path() / "coral_dash_live_multi.mpd";
  const auto manifest = [](const std::string& publishTime, const std::string& extraSegment) {
    return "<MPD type=\"dynamic\" minimumUpdatePeriod=\"PT1S\""
           " availabilityStartTime=\"2024-01-01T00:00:00Z\""
           " publishTime=\"" + publishTime + "\">"
           "<Period id=\"p0\" start=\"PT0S\"><AdaptationSet mimeType=\"video/mp4\">"
           "<Representation id=\"v0\"><SegmentList timescale=\"1000\" duration=\"2000\">"
           "<SegmentURL media=\"a-0.m4s\"/></SegmentList></Representation></AdaptationSet></Period>"
           "<Period id=\"p1\" start=\"PT5S\"><AdaptationSet mimeType=\"video/mp4\">"
           "<Representation id=\"v1\"><SegmentList timescale=\"1000\" duration=\"2000\">"
           "<SegmentURL media=\"b-0.m4s\"/>" + extraSegment +
           "</SegmentList></Representation></AdaptationSet></Period></MPD>";
  };
  {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << manifest("2024-01-01T00:00:00Z", "");
  }
  auto caller = std::make_shared<Caller>();
  auto source = std::make_shared<DashLiveMediaSource>(MediaItem::fromUrl(path.string()),
      path.string(), createDefaultDataSourceFactory());
  source->prepareSource(caller);
  ASSERT_TRUE(caller->timeline != nullptr);
  EXPECT_EQ(caller->timeline->getPeriodCount(), 2);

  {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << manifest("2024-01-01T00:00:01Z", "<SegmentURL media=\"b-1.m4s\"/>");
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(1100));
  EXPECT_TRUE(source->refreshIfNeeded());
  EXPECT_EQ(source->getRefreshCount(), 1U);
  EXPECT_EQ(source->getAppendedSegmentCount(), 1U);
  source->releaseSource(caller);
  std::filesystem::remove(path);
}

TEST(DashLiveRefreshTest, RebuildsWhenAPeriodIsAdded) {
  const auto path = std::filesystem::temp_directory_path() / "coral_dash_live_add_period.mpd";
  const std::string head =
      "<MPD type=\"dynamic\" minimumUpdatePeriod=\"PT1S\""
      " availabilityStartTime=\"2024-01-01T00:00:00Z\" publishTime=\"";
  const std::string tail = "\">";
  const std::string p0 =
      "<Period id=\"p0\" start=\"PT0S\"><AdaptationSet mimeType=\"video/mp4\">"
      "<Representation id=\"v0\"><SegmentList timescale=\"1000\" duration=\"2000\">"
      "<SegmentURL media=\"a-0.m4s\"/></SegmentList></Representation></AdaptationSet></Period>";
  const std::string p1 =
      "<Period id=\"p1\" start=\"PT5S\"><AdaptationSet mimeType=\"video/mp4\">"
      "<Representation id=\"v1\"><SegmentList timescale=\"1000\" duration=\"2000\">"
      "<SegmentURL media=\"b-0.m4s\"/></SegmentList></Representation></AdaptationSet></Period>";
  {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << head << "2024-01-01T00:00:00Z" << tail << p0 << "</MPD>";
  }
  auto caller = std::make_shared<Caller>();
  auto source = std::make_shared<DashLiveMediaSource>(MediaItem::fromUrl(path.string()),
      path.string(), createDefaultDataSourceFactory());
  source->prepareSource(caller);
  ASSERT_TRUE(caller->timeline != nullptr);
  EXPECT_EQ(caller->timeline->getPeriodCount(), 1);

  {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << head << "2024-01-01T00:00:01Z" << tail << p0 << p1 << "</MPD>";
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(1100));
  EXPECT_TRUE(source->refreshIfNeeded());
  EXPECT_EQ(caller->timeline->getPeriodCount(), 2);
  source->releaseSource(caller);
  std::filesystem::remove(path);
}
TEST(DashLiveRefreshTest, RebuildsWhenAPeriodIsRemoved) {
  const auto path = std::filesystem::temp_directory_path() / "coral_dash_live_remove_period.mpd";
  const std::string head =
      "<MPD type=\"dynamic\" minimumUpdatePeriod=\"PT1S\""
      " availabilityStartTime=\"2024-01-01T00:00:00Z\" publishTime=\"";
  const std::string p0 =
      "<Period id=\"p0\" start=\"PT0S\"><AdaptationSet mimeType=\"video/mp4\">"
      "<Representation id=\"v0\"><SegmentList timescale=\"1000\" duration=\"2000\">"
      "<SegmentURL media=\"a-0.m4s\"/></SegmentList></Representation></AdaptationSet></Period>";
  const std::string p1 =
      "<Period id=\"p1\" start=\"PT5S\"><AdaptationSet mimeType=\"video/mp4\">"
      "<Representation id=\"v1\"><SegmentList timescale=\"1000\" duration=\"2000\">"
      "<SegmentURL media=\"b-0.m4s\"/></SegmentList></Representation></AdaptationSet></Period>";
  {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << head << "2024-01-01T00:00:00Z\">" << p0 << p1 << "</MPD>";
  }
  auto caller = std::make_shared<Caller>();
  auto source = std::make_shared<DashLiveMediaSource>(MediaItem::fromUrl(path.string()),
      path.string(), createDefaultDataSourceFactory());
  source->prepareSource(caller);
  ASSERT_TRUE(caller->timeline != nullptr);
  EXPECT_EQ(caller->timeline->getPeriodCount(), 2);

  {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << head << "2024-01-01T00:00:01Z\">" << p0 << "</MPD>";
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(1100));
  EXPECT_TRUE(source->refreshIfNeeded());
  EXPECT_EQ(caller->timeline->getPeriodCount(), 1);
  source->releaseSource(caller);
  std::filesystem::remove(path);
}
} // namespace
} // namespace coral
