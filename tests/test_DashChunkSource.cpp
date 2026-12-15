#include <coral/drm/ClearKeyDrmSession.h>
#include <coral/source/chunk/ChunkMediaPeriod.h>
#include <coral/source/chunk/MultiStreamChunkMediaPeriod.h>
#include <coral/source/chunk/ChunkSampleStream.h>
#include <coral/source/chunk/ContainerMediaChunk.h>
#include <coral/selection/FixedTrackSelection.h>
#include <coral/source/chunk/InitializationChunk.h>
#include <coral/source/dash/DashChunkSource.h>
#include <coral/source/dash/DashSegmentIndex.h>
#include <coral/source/dash/EventSampleStream.h>

#include "source/dash/DashPeriodMediaSource.h"
#include <coral/upstream/DefaultAllocator.h>

#include "TestMedia.h"

#include <coral/datasource/DataSource.h>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <map>
#include <stdexcept>
#include <thread>

namespace coral {
namespace {

/** Sets or clears a process environment variable on every test platform. */
void setTestEnvironment(const char* name, const char* value) {
#if defined(_WIN32)
  _putenv_s(name, value);
#else
  if (value == nullptr || value[0] == '\0') {
    (void) unsetenv(name);
  } else {
    (void) setenv(name, value, 1);
  }
#endif
}

DashRepresentation makeRepresentation() {
  DashRepresentation representation;
  representation.id = "v";
  representation.initializationUrl = "init.mp4";
  representation.segmentUrls = {"a.m4s", "b.m4s"};
  representation.segmentDurationsUs = {2'000'000, 2'000'000};
  representation.segmentStartTimesUs = {0, 2'000'000};
  return representation;
}

TEST(DashChunkSourceTest, EmitsInitializationAndMediaChunks) {
  auto source = std::make_shared<DashChunkSource>(makeRepresentation(), nullptr);
  ASSERT_EQ(source->getChunkCount(), 3U);
  ChunkHolder holder;
  source->getNextChunk(LoadingInfo{}, 0, {}, holder);
  ASSERT_NE(dynamic_cast<InitializationChunk*>(holder.chunk.get()), nullptr);
  source->getNextChunk(LoadingInfo{}, 0, {}, holder);
  auto first = dynamic_cast<ContainerMediaChunk*>(holder.chunk.get());
  ASSERT_NE(first, nullptr);
  EXPECT_EQ(first->getUri(), "a.m4s");
  EXPECT_EQ(first->getStartTimeUs(), 0);
  EXPECT_EQ(first->getEndTimeUs(), 2'000'000);
  source->getNextChunk(LoadingInfo{}, 0, {}, holder);
  auto second = dynamic_cast<ContainerMediaChunk*>(holder.chunk.get());
  ASSERT_NE(second, nullptr);
  EXPECT_EQ(second->getUri(), "b.m4s");
  EXPECT_EQ(second->getStartTimeUs(), 2'000'000);
  source->getNextChunk(LoadingInfo{}, 0, {}, holder);
  EXPECT_TRUE(holder.endOfStream);
}

class DashPeriodCallback final : public MediaPeriod::Callback {
public:
  void onPrepared(const std::shared_ptr<MediaPeriod>&) override { prepared = true; }
  void onContinueLoadingRequested(const std::shared_ptr<MediaPeriod>&) override {}
  bool prepared = false;
};

TEST(DashChunkSourceTest, MediaPeriodPreparesFromDashChunks) {
  const std::vector<uint8_t> mp4 = test::buildMp4(3);
  DashRepresentation representation;
  representation.id = "v";
  representation.mimeType = "audio/mp4";
  representation.language = "fr";
  representation.bandwidth = 128000;
  representation.segmentUrls = {"a.m4s", "b.m4s"};
  representation.segmentDurationsUs = {2'000'000, 2'000'000};
  representation.segmentStartTimesUs = {0, 2'000'000};
  auto factory = [mp4](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(mp4);
  };
  auto source = std::make_shared<DashChunkSource>(representation, factory);
  auto allocator = std::make_shared<DefaultAllocator>(false, 4 * 1024 * 1024);
  auto format = MediaFormat::CreateAudioFormat(representation.mimeType, 0, 0);
  format->setLanguage(representation.language);
  format->setAverageBitrate(representation.bandwidth);
  auto group = std::make_shared<TrackGroup>(MediaType::kMediaTypeAudio, format);
  auto period = std::make_shared<ChunkMediaPeriod>(
      source, MediaType::kMediaTypeAudio, allocator, group);
  DashPeriodCallback callback;
  period->prepare(&callback, 0);
  for (int i = 0; i < 100 && !callback.prepared; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  ASSERT_TRUE(callback.prepared);
  ASSERT_EQ(period->getTrackGroups()->length(), 1);
  ASSERT_EQ(period->getTrackGroups()->get(0)->length(), 1);
  EXPECT_EQ(period->getTrackGroups()->get(0)->getFormat(0)->getLanguage(), "fr");
  period->release();
}

TEST(DashChunkSourceTest, SelectsAnAdaptiveRepresentation) {
  DashRepresentation low = makeRepresentation();
  low.id = "low";
  low.segmentUrls = {"low-a.m4s"};
  low.segmentDurationsUs = {2'000'000};
  low.segmentStartTimesUs = {0};
  DashRepresentation high = makeRepresentation();
  high.id = "high";
  high.segmentUrls = {"high-a.m4s"};
  high.segmentDurationsUs = {2'000'000};
  high.segmentStartTimesUs = {0};
  auto source = std::make_shared<DashChunkSource>(
      std::vector<DashRepresentation>{low, high}, nullptr);
  ASSERT_EQ(source->getRepresentationCount(), 2U);
  ChunkHolder holder;
  source->getNextChunk(LoadingInfo{}, 0, {}, holder);
  source->getNextChunk(LoadingInfo{}, 0, {}, holder);
  ASSERT_NE(dynamic_cast<ContainerMediaChunk*>(holder.chunk.get()), nullptr);
  EXPECT_EQ(dynamic_cast<ContainerMediaChunk*>(holder.chunk.get())->getUri(), "low-a.m4s");
  ASSERT_TRUE(source->selectRepresentation(1));
  EXPECT_EQ(source->getActiveRepresentationIndex(), 1U);
  source->getNextChunk(LoadingInfo{}, 0, {}, holder);
  ASSERT_NE(dynamic_cast<ContainerMediaChunk*>(holder.chunk.get()), nullptr);
  EXPECT_EQ(dynamic_cast<ContainerMediaChunk*>(holder.chunk.get())->getUri(), "high-a.m4s");
}

TEST(DashChunkSourceTest, SwitchesAtThePlaybackPosition) {
  DashRepresentation low = makeRepresentation();
  low.id = "low";
  low.segmentUrls = {"low-a.m4s", "low-b.m4s"};
  low.segmentDurationsUs = {2'000'000, 2'000'000};
  low.segmentStartTimesUs = {0, 2'000'000};
  DashRepresentation high = makeRepresentation();
  high.id = "high";
  high.segmentUrls = {"high-a.m4s", "high-b.m4s"};
  high.segmentDurationsUs = {2'000'000, 2'000'000};
  high.segmentStartTimesUs = {0, 2'000'000};
  auto source = std::make_shared<DashChunkSource>(
      std::vector<DashRepresentation>{low, high}, nullptr);
  ASSERT_TRUE(source->selectRepresentation(1, 2'500'000));
  ChunkHolder holder;
  source->getNextChunk(LoadingInfo{}, 0, {}, holder);
  auto chunk = dynamic_cast<ContainerMediaChunk*>(holder.chunk.get());
  ASSERT_NE(chunk, nullptr);
  EXPECT_EQ(chunk->getUri(), "high-b.m4s");
  EXPECT_EQ(chunk->getStartTimeUs(), 2'000'000);
}

TEST(DashChunkSourceTest, KeepsTheQueueAcrossASelectionSwitch) {
  const std::vector<uint8_t> mp4 = test::buildMp4(3);
  DashRepresentation low;
  low.id = "low";
  low.mimeType = "audio/mp4";
  low.bandwidth = 64000;
  low.segmentUrls = {"low-a.m4s", "low-b.m4s"};
  low.segmentDurationsUs = {2'000'000, 2'000'000};
  low.segmentStartTimesUs = {0, 2'000'000};
  DashRepresentation high = low;
  high.id = "high";
  high.bandwidth = 128000;
  high.segmentUrls = {"high-a.m4s", "high-b.m4s"};
  auto factory = [mp4](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(mp4);
  };
  auto source = std::make_shared<DashChunkSource>(
      std::vector<DashRepresentation>{low, high}, factory);
  auto allocator = std::make_shared<DefaultAllocator>(false, 4 * 1024 * 1024);
  auto lowFormat = MediaFormat::CreateAudioFormat("audio/mp4", 0, 0);
  lowFormat->setAverageBitrate(low.bandwidth);
  auto highFormat = MediaFormat::CreateAudioFormat("audio/mp4", 0, 0);
  highFormat->setAverageBitrate(high.bandwidth);
  auto group = std::make_shared<TrackGroup>(
      MediaType::kMediaTypeAudio, std::vector<std::shared_ptr<MediaFormat>>{lowFormat, highFormat});
  auto period = std::make_shared<ChunkMediaPeriod>(
      source, MediaType::kMediaTypeAudio, allocator, group);
  DashPeriodCallback callback;
  period->prepare(&callback, 0);
  for (int i = 0; i < 100 && !callback.prepared; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  ASSERT_TRUE(callback.prepared);
  ASSERT_NE(period->getStream(), nullptr);
  ASSERT_NE(period->getStream()->getSampleQueue(), nullptr);
  const auto formatBefore = period->getStream()->getSampleQueue()->getUpstreamFormat();
  auto selection = std::make_shared<FixedTrackSelection>(group, 1);
  std::vector<std::shared_ptr<TrackSelection>> selections{selection};
  std::vector<std::shared_ptr<SampleStream>> streams;
  std::vector<bool> resets;
  period->selectTracks(selections, {false}, streams, resets, 1'500'000);
  EXPECT_EQ(source->getActiveRepresentationIndex(), 1U);
  EXPECT_EQ(period->getStream()->getSampleQueue()->getUpstreamFormat(), formatBefore);
  period->release();
}

TEST(DashChunkSourceTest, PeriodAcceptsADrmSessionManager) {
  const std::vector<uint8_t> mp4 = test::buildMp4(2);
  DashRepresentation representation;
  representation.id = "v";
  representation.mimeType = "audio/mp4";
  representation.segmentUrls = {"a.m4s"};
  representation.segmentDurationsUs = {2'000'000};
  representation.segmentStartTimesUs = {0};
  std::map<std::string, std::vector<uint8_t>> keys;
  keys["00010203"] = std::vector<uint8_t>(16, 7);
  auto manager = std::make_shared<ClearKeyDrmSessionManager>(std::move(keys));
  DrmInitData initData;
  DrmSchemeInitData scheme;
  scheme.keyId = {0, 1, 2, 3};
  initData.add(std::move(scheme));
  auto factory = [mp4](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(mp4);
  };
  auto source = std::make_shared<DashChunkSource>(representation, factory);
  auto allocator = std::make_shared<DefaultAllocator>(false, 4 * 1024 * 1024);
  auto format = MediaFormat::CreateAudioFormat("audio/mp4", 0, 0);
  auto group = std::make_shared<TrackGroup>(MediaType::kMediaTypeAudio, format);
  auto period = std::make_shared<ChunkMediaPeriod>(
      source, MediaType::kMediaTypeAudio, allocator, group, manager, initData);
  DashPeriodCallback callback;
  period->prepare(&callback, 0);
  for (int i = 0; i < 100 && !callback.prepared; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  EXPECT_TRUE(callback.prepared);
  period->release();
}

TEST(DashChunkSourceTest, ResolvesSampleKeysThroughTheChunkPeriod) {
  const std::vector<uint8_t> mp4 = test::withSeigSampleGroups(test::buildMp4(2));
  DashRepresentation representation;
  representation.id = "v";
  representation.mimeType = "audio/mp4";
  representation.segmentUrls = {"media.mp4"};
  representation.segmentDurationsUs = {2'000'000};
  representation.segmentStartTimesUs = {0};
  std::string kidA;
  std::string kidB;
  for (int i = 0; i < 16; ++i) {
    kidA += "a1";
    kidB += "b2";
  }
  std::map<std::string, std::vector<uint8_t>> keys;
  keys[kidA] = std::vector<uint8_t>(16, 0x11);
  keys[kidB] = std::vector<uint8_t>(16, 0x22);
  auto manager = std::make_shared<ClearKeyDrmSessionManager>(std::move(keys));
  auto factory = [mp4](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(mp4);
  };
  auto source = std::make_shared<DashChunkSource>(representation, factory);
  auto allocator = std::make_shared<DefaultAllocator>(false, 4 * 1024 * 1024);
  auto format = MediaFormat::CreateAudioFormat("audio/mp4", 0, 0);
  auto group = std::make_shared<TrackGroup>(MediaType::kMediaTypeAudio, format);
  auto period = std::make_shared<ChunkMediaPeriod>(
      source, MediaType::kMediaTypeAudio, allocator, group, manager, DrmInitData{});
  DashPeriodCallback callback;
  period->prepare(&callback, 0);
  for (int i = 0; i < 100 && !callback.prepared; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  ASSERT_TRUE(callback.prepared);
  auto stream = period->getStream();
  ASSERT_NE(stream, nullptr);
  FormatHolder holder;
  auto buffer = std::make_shared<AVPacketBuffer>(MediaType::kMediaTypeAudio);
  ASSERT_EQ(stream->readData(holder, buffer.get(), true),
      SampleStream::ReadDataResult::kResultFormatRead);
  ASSERT_EQ(stream->readData(holder, buffer.get(), false),
      SampleStream::ReadDataResult::kResultBufferRead);
  ASSERT_NE(buffer->cryptoInfo(), nullptr);
  EXPECT_EQ(buffer->cryptoInfo()->keyData(), std::vector<uint8_t>(16, 0x11));
  period->release();
}

TEST(DashChunkSourceTest, UpdatesRepresentationsForLiveRefresh) {
  auto source = std::make_shared<DashChunkSource>(makeRepresentation(), nullptr);
  ASSERT_EQ(source->getChunkCount(), 3U);
  DashRepresentation updated = makeRepresentation();
  updated.segmentUrls.push_back("c.m4s");
  updated.segmentDurationsUs.push_back(2'000'000);
  updated.segmentStartTimesUs.push_back(4'000'000);
  source->updateRepresentations({updated});
  EXPECT_EQ(source->getChunkCount(), 4U);
  EXPECT_EQ(source->getRepresentation().segmentUrls.size(), 3U);
}

class EmessageListener final : public MediaSourceEventListener {
public:
  void onEmsg(int, const std::optional<MediaPeriodId>&, const EmsgEvent&) override {
    ++count;
  }
  int count = 0;
};

class DashPeriodSourceCaller final : public MediaSourceCaller {
public:
  void onSourceInfoRefreshed(const std::shared_ptr<MediaSource>&,
      const std::shared_ptr<Timeline>& newTimeline) override {
    timeline = newTimeline;
  }
  std::shared_ptr<Timeline> timeline;
};

class ThrowingDataSource final : public AVDataSource {
public:
  bool open(const std::string&) override { return true; }
  int readAt(long, uint8_t*, size_t, size_t) override {
    throw std::runtime_error("network read failed");
  }
  [[nodiscard]] long getLength() const override { return -1; }
  [[nodiscard]] const std::string& getUri() const override { return uri_; }
  void close() override {}
  [[nodiscard]] bool isOpen() const override { return true; }

private:
  std::string uri_;
};

TEST(DashChunkSourceTest, ForwardsEmsgBoxesFromMediaChunks) {
  std::vector<uint8_t> data = test::buildMp4(2);
  std::vector<uint8_t> payload{0, 0, 0, 0};
  auto appendString = [&payload](const std::string& value) {
    payload.insert(payload.end(), value.begin(), value.end());
    payload.push_back(0);
  };
  auto appendUint32 = [&payload](uint32_t value) {
    payload.push_back(static_cast<uint8_t>(value >> 24));
    payload.push_back(static_cast<uint8_t>(value >> 16));
    payload.push_back(static_cast<uint8_t>(value >> 8));
    payload.push_back(static_cast<uint8_t>(value));
  };
  appendString("urn:test:emsg");
  appendString("1");
  appendUint32(1000);
  appendUint32(1000);
  appendUint32(1000);
  appendUint32(1);
  const uint32_t boxSize = static_cast<uint32_t>(payload.size() + 8);
  const std::vector<uint8_t> header{static_cast<uint8_t>(boxSize >> 24),
      static_cast<uint8_t>(boxSize >> 16), static_cast<uint8_t>(boxSize >> 8),
      static_cast<uint8_t>(boxSize), 'e', 'm', 's', 'g'};
  data.insert(data.end(), header.begin(), header.end());
  data.insert(data.end(), payload.begin(), payload.end());
  auto delivered = std::make_shared<std::atomic<int>>(0);
  auto handler = std::make_shared<PlayerEmsgHandler>(
      [delivered](const EmsgEvent&) { ++(*delivered); });
  DashRepresentation representation;
  representation.id = "v";
  representation.mimeType = "audio/mp4";
  representation.baseUrl = "https://cdn.test/";
  representation.segmentUrls = {"https://cdn.test/seg.m4s"};
  representation.segmentDurationsUs = {2'000'000};
  representation.segmentStartTimesUs = {0};
  auto factory = [data](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(data);
  };
  auto source = std::make_shared<DashChunkSource>(representation, factory);
  source->setEmsgHandler(handler);
  auto allocator = std::make_shared<DefaultAllocator>(false, 4 * 1024 * 1024);
  auto format = MediaFormat::CreateAudioFormat("audio/mp4", 0, 0);
  auto group = std::make_shared<TrackGroup>(MediaType::kMediaTypeAudio, format);
  auto period = std::make_shared<ChunkMediaPeriod>(
      source, MediaType::kMediaTypeAudio, allocator, group);
  DashPeriodCallback callback;
  period->prepare(&callback, 0);
  for (int i = 0; i < 100 && !callback.prepared; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  EXPECT_TRUE(callback.prepared);
  EXPECT_GE((*delivered).load(), 1);
  period->release();
}

TEST(DashChunkSourceTest, DispatchesManifestEventsAtPeriodCreation) {
  DashRepresentation representation;
  representation.id = "v";
  representation.mimeType = "audio/mp4";
  representation.baseUrl = "https://cdn.test/";
  representation.segmentUrls = {"https://cdn.test/seg.m4s"};
  representation.segmentDurationsUs = {2'000'000};
  representation.segmentStartTimesUs = {0};
  DashEvent manifestEvent;
  manifestEvent.schemeIdUri = "urn:test:manifest";
  manifestEvent.id = "5";
  manifestEvent.presentationTimeUs = 0;
  auto factory = [](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(test::buildMp4(2));
  };
  setTestEnvironment("CORAL_USE_DASH_CHUNK_CORE", "1");
  auto source = std::make_shared<DashPeriodMediaSource>(
      MediaItem::fromUrl("memory://dash.mpd"),
      std::vector<DashRepresentation>{representation}, factory, nullptr, false,
      std::vector<DashEvent>{manifestEvent});
  auto listener = std::make_shared<EmessageListener>();
  source->addEventListener(nullptr, listener);
  auto caller = std::make_shared<DashPeriodSourceCaller>();
  source->prepareSource(caller);
  auto allocator = std::make_shared<DefaultAllocator>(false, 4 * 1024 * 1024);
  auto period = source->createPeriod(MediaPeriodId(PeriodUid("dash-period")), allocator, 0);
  ASSERT_NE(period, nullptr);
  EXPECT_EQ(period->getTrackGroups()->length(), 2);
  DashPeriodCallback callback;
  period->prepare(&callback, 0);
  for (int i = 0; i < 100 && !callback.prepared; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  EXPECT_GE(listener->count, 1);
  period->release();
  source->releaseSource(caller);
  setTestEnvironment("CORAL_USE_DASH_CHUNK_CORE", "");
}

TEST(DashChunkSourceTest, DispatchesEmsgToTheSourceListener) {
  std::vector<uint8_t> data = test::buildMp4(2);
  std::vector<uint8_t> payload{0, 0, 0, 0};
  auto appendString = [&payload](const std::string& value) {
    payload.insert(payload.end(), value.begin(), value.end());
    payload.push_back(0);
  };
  auto appendUint32 = [&payload](uint32_t value) {
    payload.push_back(static_cast<uint8_t>(value >> 24));
    payload.push_back(static_cast<uint8_t>(value >> 16));
    payload.push_back(static_cast<uint8_t>(value >> 8));
    payload.push_back(static_cast<uint8_t>(value));
  };
  appendString("urn:test:emsg");
  appendString("1");
  appendUint32(1000);
  appendUint32(1000);
  appendUint32(1000);
  appendUint32(1);
  const uint32_t boxSize = static_cast<uint32_t>(payload.size() + 8);
  const std::vector<uint8_t> header{static_cast<uint8_t>(boxSize >> 24),
      static_cast<uint8_t>(boxSize >> 16), static_cast<uint8_t>(boxSize >> 8),
      static_cast<uint8_t>(boxSize), 'e', 'm', 's', 'g'};
  data.insert(data.end(), header.begin(), header.end());
  data.insert(data.end(), payload.begin(), payload.end());
  DashRepresentation representation;
  representation.id = "v";
  representation.mimeType = "audio/mp4";
  representation.baseUrl = "https://cdn.test/";
  representation.segmentUrls = {"https://cdn.test/seg.m4s"};
  representation.segmentDurationsUs = {2'000'000};
  representation.segmentStartTimesUs = {0};
  auto factory = [data](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(data);
  };
  setTestEnvironment("CORAL_USE_DASH_CHUNK_CORE", "1");
  auto source = std::make_shared<DashPeriodMediaSource>(
      MediaItem::fromUrl("memory://dash.mpd"),
      std::vector<DashRepresentation>{representation}, factory);
  auto listener = std::make_shared<EmessageListener>();
  source->addEventListener(nullptr, listener);
  auto caller = std::make_shared<DashPeriodSourceCaller>();
  source->prepareSource(caller);
  ASSERT_NE(caller->timeline, nullptr);
  auto allocator = std::make_shared<DefaultAllocator>(false, 4 * 1024 * 1024);
  auto period = source->createPeriod(
      MediaPeriodId(PeriodUid("dash-period")), allocator, 0);
  ASSERT_NE(period, nullptr);
  DashPeriodCallback callback;
  period->prepare(&callback, 0);
  for (int i = 0; i < 100 && !callback.prepared; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  EXPECT_TRUE(callback.prepared);
  EXPECT_GE(listener->count, 1);
  period->release();
  source->releaseSource(caller);
  setTestEnvironment("CORAL_USE_DASH_CHUNK_CORE", "");
}

TEST(DashChunkSourceTest, FallsBackWhenTheFirstBaseUrlFailsMidRead) {
  const std::vector<uint8_t> mp4 = test::buildMp4(2);
  DashRepresentation representation;
  representation.id = "v";
  representation.mimeType = "audio/mp4";
  representation.baseUrl = "https://bad.test/";
  representation.baseUrls = {"https://bad.test/", "https://good.test/"};
  representation.segmentUrls = {"https://bad.test/seg.m4s"};
  representation.segmentDurationsUs = {2'000'000};
  representation.segmentStartTimesUs = {0};
  auto factory = [mp4](const std::string& uri) -> std::shared_ptr<AVDataSource> {
    if (uri.rfind("https://bad.test/", 0) == 0) {
      return std::make_shared<ThrowingDataSource>();
    }
    return std::make_shared<AVByteArrayDataSource>(mp4);
  };
  auto source = std::make_shared<DashChunkSource>(representation, factory);
  auto allocator = std::make_shared<DefaultAllocator>(false, 4 * 1024 * 1024);
  auto format = MediaFormat::CreateAudioFormat("audio/mp4", 0, 0);
  auto group = std::make_shared<TrackGroup>(MediaType::kMediaTypeAudio, format);
  auto period = std::make_shared<ChunkMediaPeriod>(
      source, MediaType::kMediaTypeAudio, allocator, group);
  DashPeriodCallback callback;
  period->prepare(&callback, 0);
  for (int i = 0; i < 100 && !callback.prepared; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  EXPECT_TRUE(callback.prepared);
  period->release();
}

TEST(DashChunkSourceTest, PreparesTtmlSubtitleSegments) {
  const std::string ttml =
      "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
      "<tt xmlns=\"http://www.w3.org/ns/ttml\"><body><div>"
      "<p begin=\"0s\" end=\"2s\">hello</p></div></body></tt>";
  const std::vector<uint8_t> bytes(ttml.begin(), ttml.end());
  DashRepresentation representation;
  representation.id = "sub";
  representation.mimeType = "application/ttml+xml";
  representation.baseUrl = "https://cdn.test/";
  representation.segmentUrls = {"https://cdn.test/sub.ttml"};
  representation.segmentDurationsUs = {2'000'000};
  representation.segmentStartTimesUs = {0};
  auto factory = [bytes](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(bytes);
  };
  auto source = std::make_shared<DashChunkSource>(representation, factory);
  auto allocator = std::make_shared<DefaultAllocator>(false, 4 * 1024 * 1024);
  auto format = MediaFormat::CreateSubtitleFormat("application/ttml+xml");
  auto group = std::make_shared<TrackGroup>(MediaType::kMediaTypeSubtitle, format);
  auto period = std::make_shared<ChunkMediaPeriod>(
      source, MediaType::kMediaTypeSubtitle, allocator, group);
  DashPeriodCallback callback;
  period->prepare(&callback, 0);
  for (int i = 0; i < 200 && !callback.prepared; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  EXPECT_TRUE(callback.prepared);
  period->release();
}

TEST(DashChunkSourceTest, ExposesTheChunkTimeRanges) {
  DashRepresentation representation;
  representation.id = "v";
  representation.mimeType = "video/mp4";
  representation.segmentUrls = {"https://cdn.test/0.m4s", "https://cdn.test/1.m4s"};
  representation.segmentStartTimesUs = {0, 2'000'000};
  representation.segmentDurationsUs = {2'000'000, 2'000'000};
  auto source = std::make_shared<DashChunkSource>(representation, nullptr);
  auto iterator = source->newChunkIterator();
  ASSERT_NE(iterator, nullptr);
  EXPECT_FALSE(iterator->isEnd());
  EXPECT_EQ(iterator->getChunkIndex(), 0);
  EXPECT_EQ(iterator->getStartTimeUs(), 0);
  EXPECT_EQ(iterator->getEndTimeUs(), 2'000'000);
  iterator->next();
  EXPECT_EQ(iterator->getChunkIndex(), 1);
  EXPECT_EQ(iterator->getStartTimeUs(), 2'000'000);
  iterator->next();
  EXPECT_TRUE(iterator->isEnd());
}

TEST(DashChunkSourceTest, PreparesWebVttSubtitleSegments) {
  const std::string vtt = "WEBVTT\n\n00:00:00.000 --> 00:00:02.000\nhello\n";
  const std::vector<uint8_t> bytes(vtt.begin(), vtt.end());
  DashRepresentation representation;
  representation.id = "sub";
  representation.mimeType = "text/vtt";
  representation.baseUrl = "https://cdn.test/";
  representation.segmentUrls = {"https://cdn.test/sub.vtt"};
  representation.segmentDurationsUs = {2'000'000};
  representation.segmentStartTimesUs = {0};
  auto factory = [bytes](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(bytes);
  };
  auto source = std::make_shared<DashChunkSource>(representation, factory);
  auto allocator = std::make_shared<DefaultAllocator>(false, 4 * 1024 * 1024);
  auto format = MediaFormat::CreateSubtitleFormat("text/vtt");
  auto group = std::make_shared<TrackGroup>(MediaType::kMediaTypeSubtitle, format);
  auto period = std::make_shared<ChunkMediaPeriod>(
      source, MediaType::kMediaTypeSubtitle, allocator, group);
  DashPeriodCallback callback;
  period->prepare(&callback, 0);
  for (int i = 0; i < 200 && !callback.prepared; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  EXPECT_TRUE(callback.prepared);
  period->release();
}

TEST(DashChunkSourceTest, FallsBackToTheNextBaseUrl) {
  const std::vector<uint8_t> mp4 = test::buildMp4(2);
  DashRepresentation representation;
  representation.id = "v";
  representation.mimeType = "audio/mp4";
  representation.baseUrl = "https://bad.test/";
  representation.baseUrls = {"https://bad.test/", "https://good.test/"};
  representation.segmentUrls = {"https://bad.test/seg.m4s"};
  representation.segmentDurationsUs = {2'000'000};
  representation.segmentStartTimesUs = {0};
  auto factory = [mp4](const std::string& uri) -> std::shared_ptr<AVDataSource> {
    if (uri.rfind("https://bad.test/", 0) == 0) {
      return nullptr;
    }
    return std::make_shared<AVByteArrayDataSource>(mp4);
  };
  auto source = std::make_shared<DashChunkSource>(representation, factory);
  auto allocator = std::make_shared<DefaultAllocator>(false, 4 * 1024 * 1024);
  auto format = MediaFormat::CreateAudioFormat("audio/mp4", 0, 0);
  auto group = std::make_shared<TrackGroup>(MediaType::kMediaTypeAudio, format);
  auto period = std::make_shared<ChunkMediaPeriod>(
      source, MediaType::kMediaTypeAudio, allocator, group);
  DashPeriodCallback callback;
  period->prepare(&callback, 0);
  for (int i = 0; i < 100 && !callback.prepared; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  EXPECT_TRUE(callback.prepared);
  period->release();
}

TEST(DashChunkSourceTest, SeeksToTheSegmentStart) {
  auto source = std::make_shared<DashChunkSource>(makeRepresentation(), nullptr);
  EXPECT_EQ(source->getAdjustedSeekPositionUs(0), 0);
  EXPECT_EQ(source->getAdjustedSeekPositionUs(1'500'000), 0);
  EXPECT_EQ(source->getAdjustedSeekPositionUs(3'000'000), 2'000'000);
}

TEST(DashChunkSourceTest, MultiStreamPeriodPreparesAndSelectsBothGroups) {
  const std::vector<uint8_t> mp4 = test::buildMp4(2);
  auto factory = [mp4](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(mp4);
  };
  auto makeStream = [&factory](const std::string& id) {
    DashRepresentation representation;
    representation.id = id;
    representation.mimeType = "audio/mp4";
    representation.baseUrl = "https://cdn.test/";
    representation.segmentUrls = {"https://cdn.test/" + id + ".m4s"};
    representation.segmentDurationsUs = {2'000'000};
    representation.segmentStartTimesUs = {0};
    ChunkMediaStream stream;
    stream.mediaType = MediaType::kMediaTypeAudio;
    stream.chunkSource = std::make_shared<DashChunkSource>(representation, factory);
    auto format = MediaFormat::CreateAudioFormat("audio/mp4", 0, 0);
    format->setId(id == "a" ? 1 : 2);
    stream.trackGroup = std::make_shared<TrackGroup>(MediaType::kMediaTypeAudio, format);
    return stream;
  };
  std::vector<ChunkMediaStream> streams{makeStream("a"), makeStream("b")};
  auto firstGroup = streams[0].trackGroup;
  auto secondGroup = streams[1].trackGroup;
  DashEvent event;
  event.presentationTimeUs = 1'000'000;
  event.messageData = "event";
  auto eventFormat = MediaFormat::CreateSubtitleFormat("application/emsg");
  EventMediaStream eventStream;
  eventStream.trackGroup = std::make_shared<TrackGroup>(
      MediaType::kMediaTypeSubtitle, eventFormat);
  eventStream.stream = std::make_shared<EventSampleStream>(
      std::vector<DashEvent>{event}, eventFormat);
  auto eventGroup = eventStream.trackGroup;
  auto period = std::make_shared<MultiStreamChunkMediaPeriod>(
      std::move(streams), std::make_shared<DefaultAllocator>(false, 4 * 1024 * 1024),
      std::vector<EventMediaStream>{std::move(eventStream)});
  DashPeriodCallback callback;
  period->prepare(&callback, 0);
  for (int i = 0; i < 200 && !callback.prepared; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  ASSERT_TRUE(callback.prepared);
  EXPECT_EQ(period->getTrackGroups()->length(), 3);
  std::vector<std::shared_ptr<TrackSelection>> selections{
      std::make_shared<FixedTrackSelection>(firstGroup, 0),
      std::make_shared<FixedTrackSelection>(secondGroup, 0),
      std::make_shared<FixedTrackSelection>(eventGroup, 0)};
  std::vector<std::shared_ptr<SampleStream>> selected;
  std::vector<bool> resets;
  period->selectTracks(selections, {false, false}, selected, resets, 0);
  ASSERT_EQ(selected.size(), 3U);
  ASSERT_NE(selected[0], nullptr);
  ASSERT_NE(selected[1], nullptr);
  ASSERT_NE(selected[2], nullptr);
  auto firstStream = selected[0];
  std::vector<std::shared_ptr<SampleStream>> retained;
  std::vector<bool> retainedResets;
  period->selectTracks(selections, {true, true, true}, retained, retainedResets, 0);
  ASSERT_EQ(retained.size(), 3U);
  EXPECT_EQ(retained[0], firstStream);
  period->release();
}

TEST(DashChunkSourceTest, SegmentIndexMapsTimeAndSegment) {
  VectorDashSegmentIndex index({0, 2'000'000, 4'000'000}, {2'000'000, 2'000'000, 1'000'000});
  EXPECT_EQ(index.getSegmentCount(), 3);
  EXPECT_EQ(index.getSegmentNum(0), 0);
  EXPECT_EQ(index.getSegmentNum(1'500'000), 0);
  EXPECT_EQ(index.getSegmentNum(2'000'000), 1);
  EXPECT_EQ(index.getSegmentNum(4'500'000), 2);
  EXPECT_EQ(index.getTimeUs(1), 2'000'000);
  EXPECT_EQ(index.getDurationUs(2), 1'000'000);
  EXPECT_EQ(index.getTimeUs(3), -1);
}

TEST(DashChunkSourceTest, EventSampleStreamEmitsTimedEvents) {
  DashEvent first;
  first.presentationTimeUs = 1'000'000;
  first.messageData = "a";
  DashEvent second;
  second.presentationTimeUs = 2'000'000;
  second.messageData = "bc";
  EventSampleStream stream({second, first});
  FormatHolder format;
  AVPacketBuffer packet(MediaType::kMediaTypeSubtitle);
  EXPECT_EQ(stream.readData(format, &packet, true),
      SampleStream::ReadDataResult::kResultFormatRead);
  ASSERT_NE(format.format, nullptr);
  EXPECT_EQ(stream.readData(format, &packet, false),
      SampleStream::ReadDataResult::kResultBufferRead);
  EXPECT_EQ(packet.size(), 1U);
  EXPECT_EQ(packet.timeUs(), 1'000'000);
  EXPECT_EQ(stream.readData(format, &packet, false),
      SampleStream::ReadDataResult::kResultBufferRead);
  EXPECT_EQ(packet.size(), 2U);
  EXPECT_EQ(packet.timeUs(), 2'000'000);
}

} // namespace
} // namespace coral
