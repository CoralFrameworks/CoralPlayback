#include <coral/source/chunk/ChunkMediaPeriod.h>
#include <coral/source/chunk/ChunkSampleStream.h>
#include <coral/source/chunk/ContainerMediaChunk.h>
#include <coral/selection/FixedTrackSelection.h>
#include <coral/source/smoothstreaming/SmoothStreamingManifest.h>
#include <coral/source/SampleStream.h>
#include <coral/upstream/DefaultAllocator.h>

#include "SsChunkCoreSource.h"
#include "TestMedia.h"

#include <coral/datasource/DataSource.h>

#include <gtest/gtest.h>

#include <chrono>
#include <thread>

namespace coral {
namespace {

class SsPeriodCallback final : public MediaPeriod::Callback {
public:
  void onPrepared(const std::shared_ptr<MediaPeriod>&) override { prepared = true; }
  void onContinueLoadingRequested(const std::shared_ptr<MediaPeriod>&) override {}
  bool prepared = false;
};

TEST(SsChunkCoreSourceTest, PreparesAChunkPeriodFromSmoothFragments) {
  const std::vector<uint8_t> mp4 = test::buildMp4(2);
  HlsSegment fragment;
  fragment.uri = "memory://fragment";
  fragment.startTimeUs = 0;
  fragment.durationUs = 2'000'000;
  auto factory = [mp4](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(mp4);
  };
  auto source = std::make_shared<SsChunkCoreSource>(
      std::vector<uint8_t>{}, std::vector<HlsSegment>{fragment}, factory);
  auto allocator = std::make_shared<DefaultAllocator>(false, 4 * 1024 * 1024);
  auto format = MediaFormat::CreateAudioFormat("audio/mp4", 0, 0);
  auto group = std::make_shared<TrackGroup>(MediaType::kMediaTypeAudio, format);
  auto period = std::make_shared<ChunkMediaPeriod>(
      source, MediaType::kMediaTypeAudio, allocator, group);
  SsPeriodCallback callback;
  period->prepare(&callback, 0);
  for (int i = 0; i < 100 && !callback.prepared; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  EXPECT_TRUE(callback.prepared);
  EXPECT_EQ(source->getChunkCount(), 1U);
  period->release();
}

TEST(SsChunkCoreSourceTest, SelectsAQualityLevelAtAChunkBoundary) {
  HlsSegment low;
  low.uri = "low";
  low.durationUs = 2'000'000;
  HlsSegment high;
  high.uri = "high";
  high.durationUs = 2'000'000;
  auto factory = [](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(std::vector<uint8_t>{});
  };
  std::vector<SsChunkCoreVariant> variants{
      {std::vector<uint8_t>{}, {low}}, {std::vector<uint8_t>{}, {high}}};
  auto source = std::make_shared<SsChunkCoreSource>(variants, factory);
  ASSERT_EQ(source->getRepresentationCount(), 2U);
  ChunkHolder holder;
  source->getNextChunk(LoadingInfo{}, 0, {}, holder);
  ASSERT_NE(dynamic_cast<ContainerMediaChunk*>(holder.chunk.get()), nullptr);
  EXPECT_EQ(dynamic_cast<ContainerMediaChunk*>(holder.chunk.get())->getUri(), "low");
  ASSERT_TRUE(source->selectRepresentation(1));
  source->getNextChunk(LoadingInfo{}, 0, {}, holder);
  ASSERT_NE(dynamic_cast<ContainerMediaChunk*>(holder.chunk.get()), nullptr);
  EXPECT_EQ(dynamic_cast<ContainerMediaChunk*>(holder.chunk.get())->getUri(), "high");
}

TEST(SsChunkCoreSourceTest, AppendsLiveFragments) {
  HlsSegment first;
  first.uri = "first";
  first.durationUs = 2'000'000;
  auto factory = [](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(std::vector<uint8_t>{});
  };
  std::vector<SsChunkCoreVariant> variants{{std::vector<uint8_t>{}, {first}}};
  auto source = std::make_shared<SsChunkCoreSource>(variants, factory);
  ASSERT_EQ(source->getChunkCount(), 1U);
  HlsSegment second;
  second.uri = "second";
  second.durationUs = 2'000'000;
  source->appendFragments(0, {second});
  EXPECT_EQ(source->getChunkCount(), 2U);
  ChunkHolder holder;
  source->getNextChunk(LoadingInfo{}, 0, {}, holder);
  source->getNextChunk(LoadingInfo{}, 0, {}, holder);
  ASSERT_NE(dynamic_cast<ContainerMediaChunk*>(holder.chunk.get()), nullptr);
  EXPECT_EQ(dynamic_cast<ContainerMediaChunk*>(holder.chunk.get())->getUri(), "second");
}

TEST(SsChunkCoreSourceTest, LiveSourceUsesOneStreamingChunk) {
  const std::vector<uint8_t> mp4 = test::buildMp4(2);
  HlsSegment first;
  first.uri = "memory://first";
  first.durationUs = 2'000'000;
  auto factory = [mp4](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(mp4);
  };
  std::vector<SsChunkCoreVariant> variants{{std::vector<uint8_t>{}, {first}}};
  auto source = std::make_shared<SsChunkCoreSource>(variants, factory, true);
  EXPECT_EQ(source->getChunkCount(), 1U);
  HlsSegment second;
  second.uri = "memory://second";
  second.durationUs = 2'000'000;
  source->appendFragments(0, {second});
  EXPECT_EQ(source->getChunkCount(), 1U);
  source->release();
}

TEST(SsChunkCoreSourceTest, PeriodLoadsTwoFragments) {
  const std::vector<uint8_t> mp4 = test::buildMp4(2);
  HlsSegment first;
  first.uri = "memory://first";
  first.durationUs = 2'000'000;
  HlsSegment second = first;
  second.uri = "memory://second";
  second.startTimeUs = 2'000'000;
  auto factory = [mp4](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(mp4);
  };
  std::vector<SsChunkCoreVariant> variants{{std::vector<uint8_t>{}, {first, second}}};
  auto source = std::make_shared<SsChunkCoreSource>(variants, factory, false);
  auto allocator = std::make_shared<DefaultAllocator>(false, 4 * 1024 * 1024);
  auto format = MediaFormat::CreateAudioFormat("audio/mp4", 0, 0);
  auto group = std::make_shared<TrackGroup>(MediaType::kMediaTypeAudio, format);
  auto period = std::make_shared<ChunkMediaPeriod>(
      source, MediaType::kMediaTypeAudio, allocator, group);
  SsPeriodCallback callback;
  period->prepare(&callback, 0);
  for (int i = 0; i < 100 && !callback.prepared; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  ASSERT_TRUE(callback.prepared);
  period->continueLoading(2'000'000);
  for (int i = 0; i < 100 &&
      (period->getStream() == nullptr || period->getStream()->getMediaChunkCount() < 2); ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  ASSERT_NE(period->getStream(), nullptr);
  EXPECT_GE(period->getStream()->getMediaChunkCount(), 2U);
  period->release();
}

TEST(SsChunkCoreSourceTest, LivePeriodPreparesFromTheFirstFragment) {
  const std::vector<uint8_t> mp4 = test::buildMp4(2);
  HlsSegment first;
  first.uri = "memory://first";
  first.durationUs = 2'000'000;
  auto factory = [mp4](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(mp4);
  };
  std::vector<SsChunkCoreVariant> variants{{std::vector<uint8_t>{}, {first}}};
  auto source = std::make_shared<SsChunkCoreSource>(variants, factory, true);
  auto allocator = std::make_shared<DefaultAllocator>(false, 4 * 1024 * 1024);
  auto format = MediaFormat::CreateAudioFormat("audio/mp4", 0, 0);
  auto group = std::make_shared<TrackGroup>(MediaType::kMediaTypeAudio, format);
  auto period = std::make_shared<ChunkMediaPeriod>(
      source, MediaType::kMediaTypeAudio, allocator, group);
  SsPeriodCallback callback;
  period->prepare(&callback, 0);
  for (int i = 0; i < 200 && !callback.prepared; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  EXPECT_TRUE(callback.prepared);
  period->release();
}

TEST(SsChunkCoreSourceTest, PreparesTtmlSubtitleSegments) {
  const std::string ttml =
      "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
      "<tt xmlns=\"http://www.w3.org/ns/ttml\"><body><div>"
      "<p begin=\"0s\" end=\"2s\">hello</p></div></body></tt>";
  const std::vector<uint8_t> bytes(ttml.begin(), ttml.end());
  HlsSegment segment;
  segment.uri = "memory://subtitle.ttml";
  segment.durationUs = 2'000'000;
  auto factory = [bytes](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(bytes);
  };
  std::vector<SsChunkCoreVariant> variants{{std::vector<uint8_t>{}, {segment}}};
  auto source = std::make_shared<SsChunkCoreSource>(variants, factory, false);
  auto allocator = std::make_shared<DefaultAllocator>(false, 4 * 1024 * 1024);
  auto format = MediaFormat::CreateSubtitleFormat("application/ttml+xml");
  auto group = std::make_shared<TrackGroup>(MediaType::kMediaTypeSubtitle, format);
  auto period = std::make_shared<ChunkMediaPeriod>(
      source, MediaType::kMediaTypeSubtitle, allocator, group);
  SsPeriodCallback callback;
  period->prepare(&callback, 0);
  for (int i = 0; i < 200 && !callback.prepared; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  EXPECT_TRUE(callback.prepared);
  period->release();
}

TEST(SsChunkCoreSourceTest, SelectTracksSwitchesQualityInPlace) {
  const std::vector<uint8_t> mp4 = test::buildMp4(2);
  HlsSegment low;
  low.uri = "memory://low";
  low.durationUs = 2'000'000;
  HlsSegment high = low;
  high.uri = "memory://high";
  auto factory = [mp4](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(mp4);
  };
  std::vector<SsChunkCoreVariant> variants{
      {std::vector<uint8_t>{}, {low}}, {std::vector<uint8_t>{}, {high}}};
  auto source = std::make_shared<SsChunkCoreSource>(variants, factory);
  auto allocator = std::make_shared<DefaultAllocator>(false, 4 * 1024 * 1024);
  auto lowFormat = MediaFormat::CreateVideoFormat("video/mp4", 640, 360);
  auto highFormat = MediaFormat::CreateVideoFormat("video/mp4", 1280, 720);
  auto group = std::make_shared<TrackGroup>(MediaType::kMediaTypeVideo,
      std::vector<std::shared_ptr<MediaFormat>>{lowFormat, highFormat});
  auto period = std::make_shared<ChunkMediaPeriod>(
      source, MediaType::kMediaTypeVideo, allocator, group);
  SsPeriodCallback callback;
  period->prepare(&callback, 0);
  for (int i = 0; i < 100 && !callback.prepared; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  ASSERT_TRUE(callback.prepared);
  std::vector<std::shared_ptr<TrackSelection>> selections{
      std::make_shared<FixedTrackSelection>(group, 1)};
  std::vector<std::shared_ptr<SampleStream>> streams;
  std::vector<bool> resets;
  period->selectTracks(selections, {false}, streams, resets, 0);
  EXPECT_EQ(source->getActiveRepresentationIndex(), 1U);
  period->release();
}

} // namespace
} // namespace coral
