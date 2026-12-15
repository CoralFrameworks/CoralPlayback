#include <coral/source/chunk/ChunkMediaPeriod.h>
#include <coral/source/chunk/ChunkSampleStream.h>
#include <coral/source/MediaSource.h>
#include <coral/source/MediaItem.h>
#include <coral/source/SampleStream.h>
#include <coral/upstream/DefaultAllocator.h>

#include "HlsChunkCoreMediaSource.h"

#include <coral/datasource/DataSource.h>

#include <gtest/gtest.h>

#include "TestAssets.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

namespace coral {
namespace {

class HlsChunkCoreSubtitleTest : public ::testing::Test {
protected:
  struct SourceCaller final : MediaSourceCaller {
    void onSourceInfoRefreshed(const std::shared_ptr<MediaSource>&, const std::shared_ptr<Timeline>&) override {}
  };

  struct PeriodCallback final : MediaPeriod::Callback {
    void onPrepared(const std::shared_ptr<MediaPeriod>&) override { prepared = true; }
    void onContinueLoadingRequested(const std::shared_ptr<MediaPeriod>&) override {}
    bool prepared = false;
  };
};

TEST_F(HlsChunkCoreSubtitleTest, ReadsAWebVttCueThroughTheChunkSource) {
  const std::string vtt = "WEBVTT\n\n00:00:00.000 --> 00:00:01.000\nHello coral\n";
  const std::vector<uint8_t> bytes(vtt.begin(), vtt.end());
  auto factory = [bytes](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(bytes);
  };
  HlsSegment segment;
  segment.uri = "memory://subtitle.vtt";
  segment.durationUs = 1'000'000;
  segment.sequence = 0;
  HlsPlaylist playlist;
  playlist.segments = {segment};
  auto mediaItem = MediaItem::fromUrl("memory://playlist.m3u8");
  auto source = std::make_shared<HlsChunkCoreMediaSource>(
      mediaItem, playlist, factory, MediaType::kMediaTypeSubtitle);
  auto allocator = std::make_shared<DefaultAllocator>(false, 1024 * 1024);
  MediaPeriodId id;
  auto period = source->createPeriod(id, allocator, 0);
  ASSERT_NE(period, nullptr);
  PeriodCallback callback;
  period->prepare(&callback, 0);
  for (int i = 0; i < 100 && !callback.prepared; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  ASSERT_TRUE(callback.prepared);
  auto chunkPeriod = std::dynamic_pointer_cast<ChunkMediaPeriod>(period);
  ASSERT_NE(chunkPeriod, nullptr);
  ASSERT_NE(chunkPeriod->getStream(), nullptr);
  FormatHolder holder;
  auto buffer = std::make_shared<AVPacketBuffer>(MediaType::kMediaTypeSubtitle);
  EXPECT_EQ(chunkPeriod->getStream()->readData(holder, buffer.get(), true),
      SampleStream::ReadDataResult::kResultFormatRead);
  EXPECT_EQ(chunkPeriod->getStream()->readData(holder, buffer.get(), false),
      SampleStream::ReadDataResult::kResultBufferRead);
  const auto& data = buffer->data();
  ASSERT_NE(data, nullptr);
  const std::string cue(reinterpret_cast<const char*>(data->array()), data->limit());
  EXPECT_NE(cue.find("Hello coral"), std::string::npos);
  period->release();
}

TEST_F(HlsChunkCoreSubtitleTest, AppliesStartOffsetToTheInitialTimeline) {
  HlsSegment segment;
  segment.uri = "memory://segment";
  segment.durationUs = 5'000'000;
  HlsPlaylist playlist;
  playlist.segments = {segment};
  playlist.startOffsetUs = -2'000'000;
  auto factory = [](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(std::vector<uint8_t>{});
  };
  auto source = std::make_shared<HlsChunkCoreMediaSource>(
      MediaItem::fromUrl("memory://playlist.m3u8"), playlist, factory);
  auto timeline = source->getInitialTimeline();
  ASSERT_NE(timeline, nullptr);
  auto window = std::make_shared<Timeline::Window>();
  timeline->getWindow(0, window, 0);
  EXPECT_EQ(window->getDefaultPositionUs(), 3'000'000);
}

TEST_F(HlsChunkCoreSubtitleTest, ReadsAnMpegTsSegmentThroughTheChunkSource) {
  const auto path = std::filesystem::path(CORAL_ASSETS_DIR) / "video" / "hls_ts_segment.ts";
  if (coral::test::testAssetRoot().empty() || !std::filesystem::exists(path)) {
    GTEST_SKIP() << coral::test::testAssetMissing(path);
  }
  std::ifstream file(path, std::ios::binary);
  const std::vector<uint8_t> bytes(
      (std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  ASSERT_FALSE(bytes.empty());
  auto factory = [bytes](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(bytes);
  };
  HlsSegment segment;
  segment.uri = "memory://segment.ts";
  segment.durationUs = 2'000'000;
  HlsPlaylist playlist;
  playlist.segments = {segment};
  auto source = std::make_shared<HlsChunkCoreMediaSource>(
      MediaItem::fromUrl("memory://playlist.m3u8"), playlist, factory,
      MediaType::kMediaTypeVideo);
  auto allocator = std::make_shared<DefaultAllocator>(false, 4 * 1024 * 1024);
  auto period = source->createPeriod(MediaPeriodId(), allocator, 0);
  ASSERT_NE(period, nullptr);
  PeriodCallback callback;
  period->prepare(&callback, 0);
  for (int i = 0; i < 200 && !callback.prepared; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  EXPECT_TRUE(callback.prepared);
  period->release();
}

TEST_F(HlsChunkCoreSubtitleTest, PreparesLiveTsSegment) {
  const auto path = std::filesystem::path(CORAL_ASSETS_DIR) / "video" / "hls_ts_segment.ts";
  if (coral::test::testAssetRoot().empty() || !std::filesystem::exists(path)) {
    GTEST_SKIP() << coral::test::testAssetMissing(path);
  }
  std::ifstream file(path, std::ios::binary);
  const std::vector<uint8_t> bytes(
      (std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  auto factory = [bytes](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(bytes);
  };
  HlsSegment segment;
  segment.uri = "memory://segment.ts";
  segment.durationUs = 1'000'000;
  HlsPlaylist playlist;
  playlist.live = true;
  playlist.segments = {segment};
  auto source = std::make_shared<HlsChunkCoreMediaSource>(
      MediaItem::fromUrl("memory://playlist.m3u8"), playlist, factory,
      MediaType::kMediaTypeVideo);
  auto allocator = std::make_shared<DefaultAllocator>(false, 4 * 1024 * 1024);
  auto period = source->createPeriod(MediaPeriodId(), allocator, 0);
  ASSERT_NE(period, nullptr);
  PeriodCallback callback;
  period->prepare(&callback, 0);
  for (int i = 0; i < 200 && !callback.prepared; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  EXPECT_TRUE(callback.prepared);
  period->release();
}

} // namespace
} // namespace coral
