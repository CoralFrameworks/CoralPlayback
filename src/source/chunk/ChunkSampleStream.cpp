#include <coral/source/chunk/ChunkSampleStream.h>

#include <coral/source/chunk/BaseMediaChunk.h>
#include <coral/source/chunk/InitializationChunk.h>

#include <coral/upstream/DefaultLoadErrorHandlingPolicy.h>

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

namespace coral {

class ChunkSampleStream::OffsettingConsumer final : public AVTrackOutput::Consumer {
public:
  explicit OffsettingConsumer(std::shared_ptr<SampleQueue> queue,
      std::shared_ptr<TimestampAdjuster> adjuster = nullptr)
      : queue_(std::move(queue)), adjuster_(std::move(adjuster)) {}

  void setAdjuster(const std::shared_ptr<TimestampAdjuster>& adjuster) {
    std::lock_guard<std::mutex> lock(mutex_);
    adjuster_ = adjuster;
  }

  void setSampleOffset(const int64_t offsetUs) {
    std::lock_guard<std::mutex> lock(mutex_);
    sampleOffsetUs_ = offsetUs;
  }

  void setChunkStart(const int64_t startTimeUs) {
    std::lock_guard<std::mutex> lock(mutex_);
    startTimeUs_ = startTimeUs;
    firstSample_ = true;
  }

  void consume(const AVSample& source) override {
    auto& sample = const_cast<AVSample&>(source);
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (adjuster_ != nullptr) {
        sample.timeUs = adjuster_->adjustSampleTimestamp(sample.timeUs);
      } else {
        if (startTimeUs_ != Definitions::kTimeUnset && firstSample_) {
          offsetUs_ = startTimeUs_ - sample.timeUs;
          firstSample_ = false;
        }
        sample.timeUs += offsetUs_;
      }
      if (sampleOffsetUs_ != std::numeric_limits<int64_t>::min()) {
        sample.timeUs += sampleOffsetUs_;
      }
    }
    queue_->consume(sample);
  }

  void setFormat(const std::shared_ptr<MediaFormat>& format) override {
    queue_->setFormat(format);
  }

private:
  std::shared_ptr<SampleQueue> queue_;
  std::shared_ptr<TimestampAdjuster> adjuster_;
  std::mutex mutex_;
  int64_t startTimeUs_ = Definitions::kTimeUnset;
  int64_t offsetUs_ = 0;
  int64_t sampleOffsetUs_ = std::numeric_limits<int64_t>::min();
  bool firstSample_ = true;
};

ChunkSampleStream::ChunkSampleStream(MediaType mediaType,
    std::shared_ptr<ChunkSource> chunkSource,
    std::shared_ptr<Allocator> allocator,
    std::shared_ptr<LoadErrorHandlingPolicy> loadErrorHandlingPolicy,
    std::shared_ptr<Loader> loader)
    : mediaType_(mediaType),
      chunkSource_(std::move(chunkSource)),
      allocator_(std::move(allocator)),
      loadErrorHandlingPolicy_(std::move(loadErrorHandlingPolicy)),
      loader_(loader != nullptr ? std::move(loader)
                                : std::make_shared<Loader>(nullptr, "ChunkSampleStream")) {
  if (loadErrorHandlingPolicy_ == nullptr) {
    loadErrorHandlingPolicy_ = std::make_shared<DefaultLoadErrorHandlingPolicy>();
  }
  if (chunkSource_ != nullptr) {
    chunkSource_->setChunkAvailableCallback([this] {
      // A live append can arrive after the stream observed end-of-stream.
      loadingFinished_ = false;
      if (!isLoading()) {
        continueLoading(lastLoadedEndUs_);
      }
      if (progressCallback_) {
        progressCallback_();
      }
    });
  }
}

ChunkSampleStream::~ChunkSampleStream() {
  release();
}

const std::shared_ptr<SampleQueue>& ChunkSampleStream::selectedQueue() const {
  static const std::shared_ptr<SampleQueue> empty;
  return selectedQueueIndex_ < queues_.size() ? queues_[selectedQueueIndex_] : empty;
}

std::shared_ptr<AVTrackOutput> ChunkSampleStream::track(
    const int id,
    AVTrackOutput::SampleConsumer consumer) {
  return track(id, mediaType_, std::move(consumer));
}

void ChunkSampleStream::setDrm(std::shared_ptr<DrmSessionManager> manager,
    DrmInitData initData) {
  drmSessionManager_ = std::move(manager);
  drmInitData_ = std::move(initData);
  for (const auto& queue : queues_) {
    queue->setDrmSessionManager(drmSessionManager_);
    queue->setDrmInitData(drmInitData_);
  }
}

void ChunkSampleStream::setTimestampAdjuster(
    std::shared_ptr<TimestampAdjuster> adjuster) {
  timestampAdjuster_ = std::move(adjuster);
  for (const auto& consumer : sampleConsumers_) {
    consumer->setAdjuster(timestampAdjuster_);
  }
}

bool ChunkSampleStream::selectTrack(const int trackId) {
  for (size_t i = 0; i < trackIds_.size(); ++i) {
    if (trackIds_[i] == trackId) {
      selectedQueueIndex_ = i;
      return true;
    }
  }
  return false;
}

std::shared_ptr<AVTrackOutput> ChunkSampleStream::track(const int id,
    const MediaType type,
    AVTrackOutput::SampleConsumer consumer) {
  const MediaType queueType = type != MediaType::kMediaTypeInvalid ? type : mediaType_;
  for (size_t i = 0; i < trackIds_.size(); ++i) {
    if (trackIds_[i] == id) {
      // A new media chunk's extractor announces the same track id again. Reuse the existing
      // queue so samples append to the track instead of creating an unselected duplicate queue.
      return trackOutputs_[i];
    }
  }
  auto queue = std::make_shared<SampleQueue>(allocator_, queueType);
  queue->setUpstreamFormatChangeListener(this);
  if (drmSessionManager_ != nullptr) {
    queue->setDrmSessionManager(drmSessionManager_);
    queue->setDrmInitData(drmInitData_);
  }
  auto offsetting = std::make_shared<OffsettingConsumer>(queue, timestampAdjuster_);
  offsetting->setSampleOffset(currentSampleOffsetUs_);
  auto output = std::make_shared<AVTrackOutput>(id, offsetting);
  queues_.push_back(queue);
  trackIds_.push_back(id);
  queueTypes_.push_back(queueType);
  trackOutputs_.push_back(output);
  sampleConsumers_.push_back(offsetting);
  if (queueType == mediaType_ &&
      (selectedQueueIndex_ >= queueTypes_.size() ||
          queueTypes_[selectedQueueIndex_] != mediaType_)) {
    selectedQueueIndex_ = queues_.size() - 1;
  }
  static_cast<void>(consumer);
  return output;
}

void ChunkSampleStream::seekMap(std::shared_ptr<AVSeekMap> seekMap) {
  static_cast<void>(seekMap);
}

void ChunkSampleStream::onUpstreamFormatChanged(const std::shared_ptr<MediaFormat>& format) {
  static_cast<void>(format);
  if (formatKnownCallback_) {
    formatKnownCallback_();
  }
}

bool ChunkSampleStream::isReady() const {
  const auto& queue = selectedQueue();
  return queue != nullptr && queue->isReady(loadingFinished_);
}

SampleStream::ReadDataResult ChunkSampleStream::readData(FormatHolder& formatHolder,
    AVPacketBuffer* packetBuffer,
    const bool formatRequired) {
  const auto& queue = selectedQueue();
  if (queue == nullptr) {
    return ReadDataResult::kResultNothingRead;
  }
  return static_cast<ReadDataResult>(
      queue->readSample(formatHolder, packetBuffer, formatRequired, loadingFinished_));
}

int ChunkSampleStream::skipData(const int64_t positionUs) {
  for (const auto& queue : queues_) {
    queue->discardTo(positionUs, false, true);
  }
  return 0;
}

void ChunkSampleStream::discardBuffer(const int64_t positionUs, const bool toKeyframe) {
  for (const auto& queue : queues_) {
    queue->discardTo(positionUs, toKeyframe, false);
  }
  const auto loadingChunk = loadingLoadable_ != nullptr
      ? loadingLoadable_->getChunk()
      : nullptr;
  mediaChunks_.erase(
      std::remove_if(mediaChunks_.begin(), mediaChunks_.end(),
          [positionUs, &loadingChunk](const std::shared_ptr<MediaChunk>& chunk) {
            return chunk != loadingChunk && chunk->getEndTimeUs() <= positionUs;
          }),
      mediaChunks_.end());
}

int64_t ChunkSampleStream::getNextLoadPositionUs() const {
  if (loadingFinished_) {
    return Definitions::kTimeEndOfSource;
  }
  for (const auto& queue : queues_) {
    const int64_t largest = queue->getLargestQueuedTimestampUs();
    if (largest != Definitions::kTimeUnset && largest > lastLoadedEndUs_) {
      return largest;
    }
  }
  return lastLoadedEndUs_;
}

bool ChunkSampleStream::continueLoading(const int64_t positionUs) {
  if (loadingFinished_ || loader_->isLoading() || chunkSource_ == nullptr) {
    return false;
  }
  ChunkHolder holder;
  LoadingInfo info;
  info.playbackPositionUs = positionUs;
  chunkSource_->getNextChunk(info, lastLoadedEndUs_, mediaChunks_, holder);
  if (holder.endOfStream) {
    // A live source can append more chunks after this observation; don't latch end-of-stream.
    if (chunkSource_->isLive()) {
      return false;
    }
    loadingFinished_ = true;
    return false;
  }
  if (holder.chunk == nullptr) {
    return false;
  }
  if (auto mediaChunk = std::dynamic_pointer_cast<BaseMediaChunk>(holder.chunk);
      mediaChunk != nullptr) {
    const int64_t sampleOffsetUs = mediaChunk->getSampleOffsetUs();
    currentSampleOffsetUs_ = sampleOffsetUs;
    for (const auto& consumer : sampleConsumers_) {
      consumer->setSampleOffset(sampleOffsetUs);
    }
    const auto chunkAdjuster = mediaChunk->getTimestampAdjuster();
    if (chunkAdjuster != nullptr) {
      timestampAdjuster_ = chunkAdjuster;
      for (const auto& consumer : sampleConsumers_) {
        consumer->setAdjuster(chunkAdjuster);
      }
    } else if (mediaChunk->getClippedStartTimeUs() != Definitions::kTimeUnset) {
      for (const auto& consumer : sampleConsumers_) {
        consumer->setAdjuster(timestampAdjuster_);
        consumer->setChunkStart(mediaChunk->getClippedStartTimeUs());
      }
    }
    mediaChunk->setOutput(this);
    mediaChunks_.push_back(mediaChunk);
  } else if (auto mediaChunk = std::dynamic_pointer_cast<MediaChunk>(holder.chunk);
      mediaChunk != nullptr) {
    mediaChunks_.push_back(mediaChunk);
  }
  loadingLoadable_ = std::make_shared<ChunkLoadable>(std::move(holder.chunk));
  try {
    loader_->startLoading(loadingLoadable_, this);
  } catch (const std::exception& error) {
    loadingLoadable_.reset();
    throw std::runtime_error(std::string("could not start chunk load: ") + error.what());
  }
  return true;
}

bool ChunkSampleStream::isLoading() const {
  return loader_ != nullptr && loader_->isLoading();
}

int64_t ChunkSampleStream::seekToUs(const int64_t positionUs) {
  const int64_t adjusted = chunkSource_ != nullptr
      ? chunkSource_->getAdjustedSeekPositionUs(positionUs)
      : positionUs;
  for (const auto& queue : queues_) {
    queue->reset();
  }
  mediaChunks_.clear();
  lastSeekPositionUs_ = adjusted;
  lastLoadedEndUs_ = adjusted;
  loadingFinished_ = false;
  return adjusted;
}

void ChunkSampleStream::release() {
  // Stop a live source first so a blocking data source can unblock the loader.
  if (chunkSource_ != nullptr) {
    chunkSource_->setChunkAvailableCallback(nullptr);
    chunkSource_->release();
  }
  if (loader_ != nullptr) {
    loader_->release();
    loader_.reset();
  }
  for (const auto& queue : queues_) {
    queue->release();
  }
  queues_.clear();
  trackIds_.clear();
  queueTypes_.clear();
  trackOutputs_.clear();
  if (chunkSource_ != nullptr) {
    chunkSource_.reset();
  }
  loadingLoadable_.reset();
  mediaChunks_.clear();
}

void ChunkSampleStream::onLoadCompleted(ChunkLoadable* loadable,
    const int64_t startTimeMs,
    const int64_t loadDurationMs) {
  static_cast<void>(startTimeMs);
  static_cast<void>(loadDurationMs);
  if (loadable == nullptr) {
    return;
  }
  const auto chunk = loadable->getChunk();
  loadingLoadable_.reset();
  if (chunk == nullptr) {
    return;
  }
  lastLoadedEndUs_ = std::max(lastLoadedEndUs_, chunk->getEndTimeUs());
  if (chunkSource_ != nullptr) {
    chunkSource_->onChunkLoadCompleted(chunk);
  }
  if (dynamic_cast<InitializationChunk*>(chunk.get()) != nullptr && !loadingFinished_ &&
      chunkSource_ != nullptr) {
    // The initialization chunk configures the shared extractor; load the first media chunk so
    // the period can learn the track format.
    continueLoading(lastLoadedEndUs_);
  }
  if (progressCallback_) {
    progressCallback_();
  }
}

void ChunkSampleStream::onLoadCanceled(ChunkLoadable* loadable,
    const int64_t startTimeMs,
    const int64_t loadDurationMs,
    const bool released) {
  static_cast<void>(loadable);
  static_cast<void>(startTimeMs);
  static_cast<void>(loadDurationMs);
  static_cast<void>(released);
  loadingLoadable_.reset();
}

LoadErrorAction ChunkSampleStream::onLoadError(ChunkLoadable* loadable,
    const std::string& errorMessage,
    const int errorCount,
    const int64_t startTimeMs,
    const int64_t loadDurationMs) {
  static_cast<void>(startTimeMs);
  static_cast<void>(loadDurationMs);
  if (loadable == nullptr || chunkSource_ == nullptr) {
    return LoadErrorAction::Cancel();
  }
  const auto chunk = loadable->getChunk();
  LoadErrorHandlingPolicy::LoadErrorInfo info;
  info.errorCount = errorCount;
  info.loadDurationMs = loadDurationMs;
  if (chunk != nullptr) {
    info.url = chunk->getUri();
  }
  const bool cancel = chunkSource_->onChunkLoadError(chunk, true, info,
      *loadErrorHandlingPolicy_);
  loadingLoadable_.reset();
  return cancel ? LoadErrorAction::Retry(500) : LoadErrorAction::Cancel();
}

} // namespace coral
