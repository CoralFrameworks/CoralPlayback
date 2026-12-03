#include <coral/source/chunk/BundledChunkExtractor.h>
#include <coral/source/chunk/ChunkHolder.h>
#include <coral/source/chunk/ChunkMediaPeriod.h>
#include <coral/source/chunk/ChunkSampleStream.h>
#include <coral/source/chunk/ContainerMediaChunk.h>
#include <coral/source/chunk/DataChunk.h>
#include <coral/source/chunk/InitializationChunk.h>
#include <coral/source/chunk/MediaChunkIterator.h>
#include <coral/source/chunk/SingleSampleMediaChunk.h>
#include <coral/source/chunk/TimestampAdjuster.h>
#include <coral/upstream/DefaultAllocator.h>

#include "TestMedia.h"

#include <coral/datasource/DataSource.h>
#include <coral/extractor/Extractor.h>

#include <gtest/gtest.h>

#include <chrono>
#include <functional>
#include <memory>
#include <stdexcept>
#include <thread>
#include <vector>

namespace coral {
namespace {

class CallbackConsumer final : public AVTrackOutput::Consumer {
public:
  explicit CallbackConsumer(AVTrackOutput::SampleConsumer consumer)
      : consumer_(std::move(consumer)) {
  }
  void consume(const AVSample& sample) override { consumer_(sample); }
  void setFormat(const std::shared_ptr<MediaFormat>&) override {}

private:
  AVTrackOutput::SampleConsumer consumer_;
};

class QueueOutput final : public AVExtractorOutput {
public:
  std::shared_ptr<AVTrackOutput> track(const int id, MediaType type,
      AVTrackOutput::SampleConsumer consumer) override {
    return track(id, std::move(consumer));
  }
  std::shared_ptr<AVTrackOutput> track(const int id,
      AVTrackOutput::SampleConsumer consumer) override {
    auto wrapped = [this, consumer = std::move(consumer)](const AVSample& sample) {
      if (observer) {
        observer(sample);
      }
      if (consumer) {
        consumer(sample);
      }
    };
    auto sink = std::make_shared<CallbackConsumer>(std::move(wrapped));
    auto output = std::make_shared<AVTrackOutput>(id, sink);
    track_ = output;
    return output;
  }
  void seekMap(std::shared_ptr<AVSeekMap>) override {}

  std::shared_ptr<AVTrackOutput> track_;
  std::function<void(const AVSample&)> observer;
};

class FakeOutput final : public AVExtractorOutput {
public:
  std::shared_ptr<AVTrackOutput> track(int, MediaType, AVTrackOutput::SampleConsumer) override {
    return nullptr;
  }
  std::shared_ptr<AVTrackOutput> track(int, AVTrackOutput::SampleConsumer) override {
    return nullptr;
  }
  void seekMap(std::shared_ptr<AVSeekMap>) override {}
};

class FakeExtractor : public ChunkExtractor {
public:
  void init(AVExtractorOutput& output, const int64_t startTimeUs,
      const int64_t endTimeUs) override {
    output_ = &output;
    startTimeUs_ = startTimeUs;
    endTimeUs_ = endTimeUs;
    ++initCount_;
  }

  bool read(AVExtractorInput& input) override {
    ++readCount_;
    peekedByte_ = input.peekByte();
    return false;
  }

  void release() override {}

  AVExtractorOutput* output_ = nullptr;
  int64_t startTimeUs_ = 0;
  int64_t endTimeUs_ = 0;
  int initCount_ = 0;
  int readCount_ = 0;
  int peekedByte_ = -1;
};

class MultiTrackExtractor final : public FakeExtractor {
public:
  bool read(AVExtractorInput& input) override {
    static_cast<void>(input);
    output_->track(1, MediaType::kMediaTypeAudio, {});
    output_->track(2, MediaType::kMediaTypeVideo, {});
    return false;
  }
};

class SequenceChunkSource final : public ChunkSource {
public:
  explicit SequenceChunkSource(std::vector<std::shared_ptr<Chunk>> chunks)
      : chunks_(std::move(chunks)) {}

  int64_t getAdjustedSeekPositionUs(const int64_t positionUs) override { return positionUs; }
  void maybeThrowError() override {}
  int getPreferredQueueSize(int64_t, const std::vector<std::shared_ptr<MediaChunk>>&) override {
    return 0;
  }
  bool shouldCancelLoad(int64_t, const std::shared_ptr<Chunk>&,
      const std::vector<std::shared_ptr<MediaChunk>>&) override {
    return false;
  }
  void getNextChunk(const LoadingInfo&, int64_t,
      const std::vector<std::shared_ptr<MediaChunk>>&, ChunkHolder& out) override {
    if (next_ < chunks_.size()) {
      out.chunk = chunks_[next_++];
    } else {
      out.endOfStream = true;
    }
  }
  void onChunkLoadCompleted(const std::shared_ptr<Chunk>&) override { ++completed_; }
  bool onChunkLoadError(const std::shared_ptr<Chunk>&, bool,
      const LoadErrorHandlingPolicy::LoadErrorInfo&, LoadErrorHandlingPolicy&) override {
    return false;
  }
  void release() override {}

  size_t getNextCount() const { return next_; }
  int getCompletedCount() const { return completed_; }

private:
  std::vector<std::shared_ptr<Chunk>> chunks_;
  size_t next_ = 0;
  int completed_ = 0;
};

class EmptyChunkSource final : public ChunkSource {
public:
  int64_t getAdjustedSeekPositionUs(const int64_t positionUs) override {
    ++seekCount_;
    return positionUs;
  }
  void maybeThrowError() override {}
  int getPreferredQueueSize(int64_t, const std::vector<std::shared_ptr<MediaChunk>>&) override {
    return 0;
  }
  bool shouldCancelLoad(int64_t, const std::shared_ptr<Chunk>&,
      const std::vector<std::shared_ptr<MediaChunk>>&) override {
    return false;
  }
  void getNextChunk(const LoadingInfo&, int64_t,
      const std::vector<std::shared_ptr<MediaChunk>>&, ChunkHolder& out) override {
    out.endOfStream = true;
  }
  void onChunkLoadCompleted(const std::shared_ptr<Chunk>&) override {}
  bool onChunkLoadError(const std::shared_ptr<Chunk>&, bool,
      const LoadErrorHandlingPolicy::LoadErrorInfo&, LoadErrorHandlingPolicy&) override {
    return false;
  }
  void release() override { ++releaseCount_; }

  int releaseCount_ = 0;
  int seekCount_ = 0;
};

class SingleChunkSource final : public ChunkSource {
public:
  explicit SingleChunkSource(std::shared_ptr<Chunk> chunk) : chunk_(std::move(chunk)) {}

  int64_t getAdjustedSeekPositionUs(const int64_t positionUs) override { return positionUs; }
  void maybeThrowError() override {}
  int getPreferredQueueSize(int64_t, const std::vector<std::shared_ptr<MediaChunk>>&) override {
    return 0;
  }
  bool shouldCancelLoad(int64_t, const std::shared_ptr<Chunk>&,
      const std::vector<std::shared_ptr<MediaChunk>>&) override {
    return false;
  }
  void getNextChunk(const LoadingInfo&, int64_t,
      const std::vector<std::shared_ptr<MediaChunk>>&, ChunkHolder& out) override {
    if (!delivered_) {
      out.chunk = chunk_;
      delivered_ = true;
    } else {
      out.endOfStream = true;
    }
  }
  void onChunkLoadCompleted(const std::shared_ptr<Chunk>&) override {}
  bool onChunkLoadError(const std::shared_ptr<Chunk>&, bool,
      const LoadErrorHandlingPolicy::LoadErrorInfo&, LoadErrorHandlingPolicy&) override {
    return false;
  }
  void release() override {}

private:
  std::shared_ptr<Chunk> chunk_;
  bool delivered_ = false;
};

std::shared_ptr<DataChunk> makeChunk(const std::vector<uint8_t>& data,
    const int64_t rangeStart,
    const int64_t rangeLength) {
  auto factory = [data](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(data);
  };
  return std::make_shared<DataChunk>("memory://chunk", rangeStart, rangeLength, DataType::kMedia,
      nullptr, 1'000'000, 3'000'000, 7, std::move(factory));
}

TEST(ChunkTest, LoadsARange) {
  auto chunk = makeChunk({'a', 'b', 'c', 'd', 'e'}, 2, 3);
  chunk->load();
  EXPECT_TRUE(chunk->isLoadCompleted());
  EXPECT_EQ(chunk->getBytesLoaded(), 3);
  EXPECT_EQ(chunk->getData(), std::vector<uint8_t>({'c', 'd', 'e'}));
  EXPECT_EQ(chunk->getStartTimeUs(), 1'000'000);
  EXPECT_EQ(chunk->getEndTimeUs(), 3'000'000);
  EXPECT_EQ(chunk->getDurationUs(), 2'000'000);
  EXPECT_EQ(chunk->getLoadTaskId(), 7);
}

TEST(ChunkTest, ContainerChunkInitializesAndReadsTheExtractor) {
  auto extractor = std::make_shared<FakeExtractor>();
  FakeOutput output;
  auto factory = [](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(std::vector<uint8_t>{'x', 'y', 'z'});
  };
  auto chunk = std::make_shared<ContainerMediaChunk>("memory://chunk", 0, 3, nullptr,
      1'000'000, 3'000'000, 1'100'000, 2'900'000, 4, 9, extractor, factory);
  chunk->setOutput(&output);
  chunk->load();
  EXPECT_TRUE(chunk->isLoadCompleted());
  EXPECT_EQ(extractor->initCount_, 1);
  EXPECT_EQ(extractor->readCount_, 1);
  EXPECT_EQ(extractor->peekedByte_, 'x');
  EXPECT_EQ(extractor->startTimeUs_, 1'100'000);
  EXPECT_EQ(extractor->endTimeUs_, 2'900'000);
  EXPECT_EQ(chunk->getChunkIndex(), 4);
  EXPECT_EQ(chunk->getNextChunkIndex(), 5);
}

TEST(ChunkTest, BundledExtractorReadsARealMp4Chunk) {
  const std::vector<uint8_t> mp4 = test::buildMp4(3);
  auto factory = [mp4](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(mp4);
  };
  QueueOutput output;
  int sampleCount = 0;
  output.observer = [&sampleCount](const AVSample&) { ++sampleCount; };
  auto extractor = std::make_shared<BundledChunkExtractor>();
  auto chunk = std::make_shared<ContainerMediaChunk>("memory://chunk", 0, -1, nullptr,
      0, 3'000'000, Definitions::kTimeUnset, Definitions::kTimeUnset, 0, 11, extractor, factory);
  chunk->setOutput(&output);
  chunk->load();
  EXPECT_TRUE(chunk->isLoadCompleted());
  EXPECT_GT(sampleCount, 0);
  EXPECT_NE(output.track_, nullptr);
}

TEST(ChunkTest, InitializationChunkInitializesTheExtractor) {
  auto extractor = std::make_shared<FakeExtractor>();
  FakeOutput output;
  auto factory = [](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(std::vector<uint8_t>{'i', 'n', 'i', 't'});
  };
  auto chunk = std::make_shared<InitializationChunk>("memory://init", 0, 4, nullptr, 13,
      extractor, factory);
  chunk->setOutput(&output);
  chunk->load();
  EXPECT_TRUE(chunk->isLoadCompleted());
  EXPECT_EQ(extractor->initCount_, 1);
  EXPECT_EQ(extractor->readCount_, 1);
  EXPECT_EQ(chunk->getChunkIndex(), -1);
}

TEST(ChunkTest, SingleSampleChunkLoadsItsPayload) {
  auto factory = [](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(std::vector<uint8_t>{'s', 'u', 'b'});
  };
  auto chunk = std::make_shared<SingleSampleMediaChunk>("memory://subtitle", 0, 3, nullptr,
      1'000'000, 2'000'000, 6, 14, factory);
  chunk->load();
  EXPECT_TRUE(chunk->isLoadCompleted());
  EXPECT_EQ(chunk->getData(), std::vector<uint8_t>({'s', 'u', 'b'}));
  EXPECT_EQ(chunk->getChunkIndex(), 6);
  EXPECT_EQ(chunk->getNextChunkIndex(), 7);
}

TEST(ChunkTest, ContainerChunkRequiresAnOutput) {
  auto extractor = std::make_shared<FakeExtractor>();
  auto factory = [](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(std::vector<uint8_t>{'x'});
  };
  auto chunk = std::make_shared<ContainerMediaChunk>("memory://chunk", 0, 1, nullptr,
      0, 1'000'000, Definitions::kTimeUnset, Definitions::kTimeUnset, 0, 10, extractor, factory);
  EXPECT_THROW(chunk->load(), std::runtime_error);
  EXPECT_FALSE(chunk->isLoadCompleted());
}

TEST(ChunkTest, LoadsToEndWhenLengthIsUnset) {
  auto chunk = makeChunk({'a', 'b', 'c'}, 1, -1);
  chunk->load();
  EXPECT_TRUE(chunk->isLoadCompleted());
  EXPECT_EQ(chunk->getData(), std::vector<uint8_t>({'b', 'c'}));
}

TEST(ChunkTest, ReportsAMissingFactory) {
  auto chunk = std::make_shared<DataChunk>("memory://chunk", 0, 1, DataType::kMedia, nullptr,
      1'000'000, 2'000'000, 8, AVDataSourceFactory{});
  EXPECT_THROW(chunk->load(), std::runtime_error);
  EXPECT_FALSE(chunk->isLoadCompleted());
  EXPECT_FALSE(chunk->getLoadErrorMessage().empty());
}

TEST(ChunkTest, SampleStreamLoadsARealChunkIntoItsQueue) {
  const std::vector<uint8_t> mp4 = test::buildMp4(3);
  auto factory = [mp4](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(mp4);
  };
  auto extractor = std::make_shared<BundledChunkExtractor>();
  auto chunk = std::make_shared<ContainerMediaChunk>("memory://chunk", 0, -1, nullptr,
      0, 3'000'000, Definitions::kTimeUnset, Definitions::kTimeUnset, 0, 12, extractor, factory);
  auto source = std::make_shared<SingleChunkSource>(chunk);
  auto allocator = std::make_shared<DefaultAllocator>(false, 4 * 1024 * 1024);
  auto stream = std::make_shared<ChunkSampleStream>(
      MediaType::kMediaTypeAudio, source, allocator, nullptr);
  ASSERT_TRUE(stream->continueLoading(0));
  for (int i = 0; i < 100 &&
      (stream->getSampleQueue() == nullptr ||
          stream->getSampleQueue()->getUpstreamFormat() == nullptr);
      ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  ASSERT_NE(stream->getSampleQueue(), nullptr);
  ASSERT_NE(stream->getSampleQueue()->getUpstreamFormat(), nullptr);
  EXPECT_TRUE(stream->isReady());

  FormatHolder holder;
  auto buffer = std::make_shared<AVPacketBuffer>(MediaType::kMediaTypeAudio);
  EXPECT_EQ(stream->readData(holder, buffer.get(), true), SampleStream::ReadDataResult::kResultFormatRead);
  EXPECT_EQ(stream->readData(holder, buffer.get(), false), SampleStream::ReadDataResult::kResultBufferRead);
  stream->release();
}

TEST(ChunkTest, SampleStreamMapsMultipleTracks) {
  auto factory = [](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(std::vector<uint8_t>{'a', 'b'});
  };
  auto extractor = std::make_shared<MultiTrackExtractor>();
  auto chunk = std::make_shared<ContainerMediaChunk>("memory://multi", 0, 2, nullptr,
      0, 1'000'000, 0, 1'000'000, 0, 15, extractor, factory);
  auto source = std::make_shared<SingleChunkSource>(chunk);
  auto allocator = std::make_shared<DefaultAllocator>(false, 1024 * 1024);
  auto stream = std::make_shared<ChunkSampleStream>(
      MediaType::kMediaTypeAudio, source, allocator, nullptr);
  ASSERT_TRUE(stream->continueLoading(0));
  for (int i = 0; i < 100 && stream->getSampleQueues().size() < 2; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  ASSERT_EQ(stream->getSampleQueues().size(), 2);
  EXPECT_EQ(stream->getSampleQueues()[0]->getMediaType(), MediaType::kMediaTypeAudio);
  EXPECT_EQ(stream->getSampleQueues()[1]->getMediaType(), MediaType::kMediaTypeVideo);
  EXPECT_EQ(stream->getTrackIds(), std::vector<int>({1, 2}));
  EXPECT_TRUE(stream->selectTrack(2));
  EXPECT_EQ(stream->getSelectedQueueIndex(), 1);
  EXPECT_FALSE(stream->selectTrack(99));
  stream->release();
}

TEST(ChunkTest, SampleStreamLoadsAcrossAChunkBoundary) {
  const std::vector<uint8_t> firstMp4 = test::buildMp4(2);
  const std::vector<uint8_t> secondMp4 = test::buildMp4(3);
  auto makeChunk = [](const std::vector<uint8_t>& data, const int index) {
    auto factory = [data](const std::string&) {
      return std::make_shared<AVByteArrayDataSource>(data);
    };
    return std::make_shared<ContainerMediaChunk>("memory://chunk", 0, -1, nullptr,
        index * 2'000'000, (index + 1) * 2'000'000, Definitions::kTimeUnset,
        Definitions::kTimeUnset, index, 20 + index, std::make_shared<BundledChunkExtractor>(),
        factory);
  };
  auto source = std::make_shared<SequenceChunkSource>(
      std::vector<std::shared_ptr<Chunk>>{makeChunk(firstMp4, 0), makeChunk(secondMp4, 1)});
  auto allocator = std::make_shared<DefaultAllocator>(false, 4 * 1024 * 1024);
  auto stream = std::make_shared<ChunkSampleStream>(
      MediaType::kMediaTypeAudio, source, allocator, nullptr);
  ASSERT_TRUE(stream->continueLoading(0));
  for (int i = 0; i < 100 && source->getCompletedCount() < 1; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  ASSERT_EQ(source->getCompletedCount(), 1);
  ASSERT_TRUE(stream->continueLoading(2'000'000));
  for (int i = 0; i < 100 && source->getCompletedCount() < 2; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  EXPECT_EQ(source->getCompletedCount(), 2);
  ASSERT_NE(stream->getSampleQueue(), nullptr);
  EXPECT_GT(stream->getSampleQueue()->getLargestQueuedTimestampUs(), 0);
  EXPECT_EQ(stream->getMediaChunkCount(), 2U);
  stream->discardBuffer(2'500'000, false);
  EXPECT_EQ(stream->getMediaChunkCount(), 1U);
  EXPECT_FALSE(stream->continueLoading(4'000'000));
  EXPECT_TRUE(stream->isLoadingFinished());
  stream->release();
}

class PeriodCallback final : public MediaPeriod::Callback {
public:
  void onPrepared(const std::shared_ptr<MediaPeriod>&) override { prepared_ = true; }
  void onContinueLoadingRequested(const std::shared_ptr<MediaPeriod>&) override {}
  bool prepared_ = false;
};

TEST(ChunkTest, MediaPeriodPreparesFromARealChunk) {
  const std::vector<uint8_t> mp4 = test::buildMp4(3);
  auto factory = [mp4](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(mp4);
  };
  auto chunk = std::make_shared<ContainerMediaChunk>("memory://chunk", 0, -1, nullptr,
      0, 3'000'000, Definitions::kTimeUnset, Definitions::kTimeUnset, 0, 16,
      std::make_shared<BundledChunkExtractor>(), factory);
  auto allocator = std::make_shared<DefaultAllocator>(false, 4 * 1024 * 1024);
  auto period = std::make_shared<ChunkMediaPeriod>(
      std::vector<std::shared_ptr<Chunk>>{chunk}, MediaType::kMediaTypeAudio, allocator);
  PeriodCallback callback;
  period->prepare(&callback, 0);
  for (int i = 0; i < 100 && !callback.prepared_; ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  ASSERT_TRUE(callback.prepared_);
  ASSERT_EQ(period->getTrackGroups()->length(), 1);
  EXPECT_GT(period->getTrackGroups()->get(0)->length(), 0);
  period->release();
}

TEST(ChunkTest, LoadsWebVttThroughTheChunkCore) {
  const std::string vtt =
      "WEBVTT\n\n00:00:00.000 --> 00:00:01.000\nHello coral\n";
  const std::vector<uint8_t> bytes(vtt.begin(), vtt.end());
  auto factory = [bytes](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(bytes);
  };
  auto chunk = std::make_shared<ContainerMediaChunk>("memory://sub.vtt", 0, -1, nullptr,
      0, 1'000'000, Definitions::kTimeUnset, Definitions::kTimeUnset, 0, 30,
      std::make_shared<BundledChunkExtractor>(), factory);
  auto source = std::make_shared<SingleChunkSource>(chunk);
  auto allocator = std::make_shared<DefaultAllocator>(false, 1024 * 1024);
  auto stream = std::make_shared<ChunkSampleStream>(
      MediaType::kMediaTypeSubtitle, source, allocator, nullptr);
  ASSERT_TRUE(stream->continueLoading(0));
  for (int i = 0; i < 100 &&
      (stream->getSampleQueue() == nullptr ||
          stream->getSampleQueue()->getUpstreamFormat() == nullptr);
      ++i) {
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  ASSERT_NE(stream->getSampleQueue(), nullptr);
  ASSERT_NE(stream->getSampleQueue()->getUpstreamFormat(), nullptr);
  EXPECT_EQ(stream->getSampleQueue()->getMediaType(), MediaType::kMediaTypeSubtitle);
  FormatHolder holder;
  auto buffer = std::make_shared<AVPacketBuffer>(MediaType::kMediaTypeSubtitle);
  EXPECT_EQ(stream->readData(holder, buffer.get(), true),
      SampleStream::ReadDataResult::kResultFormatRead);
  EXPECT_EQ(stream->readData(holder, buffer.get(), false),
      SampleStream::ReadDataResult::kResultBufferRead);
  stream->release();
}

TEST(ChunkTest, SampleStreamReportsEndOfStream) {
  auto source = std::make_shared<EmptyChunkSource>();
  auto allocator = std::make_shared<DefaultAllocator>(false, 1024 * 1024);
  auto stream = std::make_shared<ChunkSampleStream>(
      MediaType::kMediaTypeAudio, source, allocator, nullptr);
  EXPECT_FALSE(stream->continueLoading(0));
  EXPECT_TRUE(stream->isLoadingFinished());
  EXPECT_EQ(stream->getNextLoadPositionUs(), Definitions::kTimeEndOfSource);
  EXPECT_FALSE(stream->isReady());
  stream->release();
  EXPECT_EQ(source->releaseCount_, 1);
}

TEST(ChunkTest, SampleStreamSeeksThroughItsChunkSource) {
  auto source = std::make_shared<EmptyChunkSource>();
  auto allocator = std::make_shared<DefaultAllocator>(false, 1024 * 1024);
  auto stream = std::make_shared<ChunkSampleStream>(
      MediaType::kMediaTypeVideo, source, allocator, nullptr);
  EXPECT_EQ(stream->seekToUs(5'000'000), 5'000'000);
  EXPECT_EQ(source->seekCount_, 1);
  EXPECT_FALSE(stream->isLoadingFinished());
  EXPECT_EQ(stream->getNextLoadPositionUs(), 5'000'000);
  stream->release();
}

TEST(ChunkTest, ClearsAHolder) {
  auto chunk = makeChunk({'a'}, 0, 1);
  ChunkHolder holder;
  holder.chunk = chunk;
  holder.endOfStream = true;
  holder.clear();
  EXPECT_EQ(holder.chunk, nullptr);
  EXPECT_FALSE(holder.endOfStream);
}

TEST(MediaChunkIteratorTest, WalksAChunkRange) {
  VectorMediaChunkIterator iterator({0, 2'000'000}, {2'000'000, 4'000'000});
  EXPECT_FALSE(iterator.isEnd());
  EXPECT_EQ(iterator.getChunkIndex(), 0);
  EXPECT_EQ(iterator.getStartTimeUs(), 0);
  EXPECT_EQ(iterator.getEndTimeUs(), 2'000'000);
  iterator.next();
  EXPECT_EQ(iterator.getChunkIndex(), 1);
  EXPECT_EQ(iterator.getStartTimeUs(), 2'000'000);
  iterator.next();
  EXPECT_TRUE(iterator.isEnd());
  EXPECT_TRUE(MediaChunkIterator::empty().isEnd());
}

TEST(ChunkTest, TimestampAdjusterOffsetsFirstSampleAndKeepsDistance) {
  TimestampAdjuster adjuster(1'000'000);
  EXPECT_FALSE(adjuster.isInitialized());
  EXPECT_EQ(adjuster.adjustSampleTimestamp(5'000'000), 1'000'000);
  EXPECT_TRUE(adjuster.isInitialized());
  EXPECT_EQ(adjuster.adjustSampleTimestamp(5'040'000), 1'040'000);
  EXPECT_EQ(adjuster.getTimestampOffsetUs(), -4'000'000);
  EXPECT_EQ(adjuster.getLastAdjustedTimestampUs(), 1'040'000);
}

TEST(ChunkTest, TimestampAdjusterNoOffsetAndTsWrap) {
  TimestampAdjuster adjuster(TimestampAdjuster::kModeNoOffset);
  EXPECT_EQ(adjuster.adjustSampleTimestamp(7'000'000), 7'000'000);
  EXPECT_EQ(adjuster.getTimestampOffsetUs(), 0);

  TimestampAdjuster ts(0);
  const int64_t first = ts.adjustTsTimestamp(0);
  EXPECT_EQ(first, 0);
  const int64_t wrapped = ts.adjustTsTimestamp(0x1FFFFFFF - 45'000);
  EXPECT_GT(wrapped, 0);
  EXPECT_LT(wrapped, 6'000'000'000LL);
}

} // namespace
} // namespace coral
