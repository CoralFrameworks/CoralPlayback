#include <coral/source/chunk/ChunkMediaPeriod.h>

#include <algorithm>
#include <utility>

namespace coral {

class ChunkMediaPeriod::VectorChunkSource final : public ChunkSource {
public:
  explicit VectorChunkSource(std::vector<std::shared_ptr<Chunk>> chunks)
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
  void onChunkLoadCompleted(const std::shared_ptr<Chunk>&) override {}
  bool onChunkLoadError(const std::shared_ptr<Chunk>&, bool,
      const LoadErrorHandlingPolicy::LoadErrorInfo&, LoadErrorHandlingPolicy&) override {
    return false;
  }
  void release() override { chunks_.clear(); }

private:
  std::vector<std::shared_ptr<Chunk>> chunks_;
  size_t next_ = 0;
};

ChunkMediaPeriod::ChunkMediaPeriod(std::vector<std::shared_ptr<Chunk>> chunks,
    const MediaType mediaType,
    std::shared_ptr<Allocator> allocator)
    : chunks_(std::move(chunks)),
      mediaType_(mediaType),
      allocator_(std::move(allocator)) {
}

ChunkMediaPeriod::ChunkMediaPeriod(std::shared_ptr<ChunkSource> chunkSource,
    const MediaType mediaType,
    std::shared_ptr<Allocator> allocator,
    std::shared_ptr<TrackGroup> fixedTrackGroup,
    std::shared_ptr<DrmSessionManager> drmSessionManager,
    DrmInitData drmInitData)
    : mediaType_(mediaType),
      allocator_(std::move(allocator)),
      chunkSource_(std::move(chunkSource)),
      fixedTrackGroup_(std::move(fixedTrackGroup)),
      drmSessionManager_(std::move(drmSessionManager)),
      drmInitData_(std::move(drmInitData)) {
  if (fixedTrackGroup_ != nullptr) {
    trackGroups_ = std::make_shared<TrackGroupArray>(fixedTrackGroup_);
  }
}

ChunkMediaPeriod::~ChunkMediaPeriod() {
  release();
}

void ChunkMediaPeriod::prepare(Callback* callback, const int64_t positionUs) {
  callback_ = callback;
  if (stream_ != nullptr) {
    if (prepared_ && callback_ != nullptr) {
      callback_->onPrepared(shared_from_this());
    }
    return;
  }
  if (chunkSource_ == nullptr) {
    chunkSource_ = std::make_shared<VectorChunkSource>(chunks_);
  }
  stream_ = std::make_shared<ChunkSampleStream>(mediaType_, chunkSource_, allocator_, nullptr);
  if (drmSessionManager_ != nullptr) {
    stream_->setDrm(drmSessionManager_, drmInitData_);
  }
  std::weak_ptr<ChunkMediaPeriod> weak = weak_from_this();
  stream_->setFormatKnownCallback([weak] {
    if (auto self = weak.lock()) {
      self->onFormatKnown();
    }
  });
  stream_->setProgressCallback([weak] {
    if (auto self = weak.lock(); self != nullptr && self->callback_ != nullptr) {
      self->callback_->onContinueLoadingRequested(self);
    }
  });
  stream_->continueLoading(positionUs);
}

void ChunkMediaPeriod::onFormatKnown() {
  if (stream_ == nullptr) {
    return;
  }
  if (fixedTrackGroup_ != nullptr) {
    bool hasUsableFormat = false;
    for (const auto& queue : stream_->getSampleQueues()) {
      const auto& format = queue->getUpstreamFormat();
      if (format != nullptr &&
          (format->isAudio() || format->isVideo() || format->isSubtitle())) {
        hasUsableFormat = true;
        break;
      }
    }
    if (!hasUsableFormat) {
      // An initialization-only chunk can report an empty format object. Keep reading media chunks
      // until the extractor publishes a usable audio/video/subtitle format.
      if (!stream_->isLoadingFinished() && !stream_->isLoading()) {
        stream_->continueLoading(stream_->getNextLoadPositionUs());
      }
      return;
    }
    if (prepared_) {
      return;
    }
    prepared_ = true;
    if (callback_ != nullptr) {
      callback_->onPrepared(shared_from_this());
    }
    return;
  }
  std::vector<std::shared_ptr<MediaFormat>> formats;
  MediaType groupType = mediaType_;
  for (const auto& queue : stream_->getSampleQueues()) {
    if (queue != nullptr && queue->getUpstreamFormat() != nullptr) {
      formats.push_back(queue->getUpstreamFormat());
      groupType = queue->getMediaType();
    }
  }
  if (formats.empty()) {
    return;
  }
  trackGroups_ = std::make_shared<TrackGroupArray>(
      std::vector<std::shared_ptr<TrackGroup>>{
          std::make_shared<TrackGroup>(groupType, formats)});
  prepared_ = true;
  if (callback_ != nullptr) {
    callback_->onPrepared(shared_from_this());
  }
}

void ChunkMediaPeriod::release() {
  callback_ = nullptr;
  if (stream_ != nullptr) {
    stream_->release();
    stream_.reset();
  }
  chunkSource_.reset();
  trackGroups_.reset();
  prepared_ = false;
}

const std::shared_ptr<TrackGroupArray>& ChunkMediaPeriod::getTrackGroups() const {
  static const auto empty = std::make_shared<TrackGroupArray>();
  return trackGroups_ != nullptr ? trackGroups_ : empty;
}

int64_t ChunkMediaPeriod::selectTracks(
    const std::vector<std::shared_ptr<TrackSelection>>& selections,
    const std::vector<bool>& mayRetainStreamFlags,
    std::vector<std::shared_ptr<SampleStream>>& streams,
    std::vector<bool>& streamResetFlags,
    const int64_t positionUs) {
  static_cast<void>(mayRetainStreamFlags);
  streams.resize(selections.size());
  streamResetFlags.resize(selections.size(), false);
  int64_t enabledPositionUs = positionUs;
  for (size_t i = 0; i < selections.size(); ++i) {
    if (selections[i] != nullptr) {
      if (fixedTrackGroup_ != nullptr &&
          selections[i]->getTrackGroup() != fixedTrackGroup_) {
        continue;
      }
      if (chunkSource_ != nullptr) {
        const int selected = selections[i]->getSelectedIndexInTrackGroup();
        if (selected >= 0) {
          // Keep the samples already queued from the previous representation; the new chunks
          // drain after them and the queue reports the format change. This is the chunk-boundary
          // switch shape: no whole-queue reset on an ABR change.
          chunkSource_->selectRepresentation(static_cast<size_t>(selected), positionUs);
        }
      }
      streams[i] = stream_;
      streamResetFlags[i] = true;
    }
  }
  return enabledPositionUs;
}

void ChunkMediaPeriod::discardBuffer(const int64_t positionUs, const bool toKeyframe) {
  if (stream_ != nullptr) {
    stream_->discardBuffer(positionUs, toKeyframe);
  }
}

int64_t ChunkMediaPeriod::readDiscontinuity() {
  return Definitions::kTimeUnset;
}

int64_t ChunkMediaPeriod::seekToUs(const int64_t positionUs) {
  return stream_ != nullptr ? stream_->seekToUs(positionUs) : positionUs;
}

int64_t ChunkMediaPeriod::getAdjustedSeekPositionUs(
    const int64_t positionUs, const SeekParameters& seekParameters) {
  static_cast<void>(seekParameters);
  return stream_ != nullptr ? stream_->seekToUs(positionUs) : positionUs;
}

int64_t ChunkMediaPeriod::getBufferedPositionUs() {
  if (stream_ == nullptr || stream_->getSampleQueue() == nullptr) {
    return 0;
  }
  return std::max<int64_t>(0, stream_->getSampleQueue()->getLargestQueuedTimestampUs());
}

int64_t ChunkMediaPeriod::getNextLoadPositionUs() {
  return stream_ != nullptr ? stream_->getNextLoadPositionUs() : 0;
}

bool ChunkMediaPeriod::continueLoading(const int64_t positionUs) {
  return stream_ != nullptr && stream_->continueLoading(positionUs);
}

bool ChunkMediaPeriod::isLoading() {
  return stream_ != nullptr && stream_->isLoading();
}

void ChunkMediaPeriod::reevaluateBuffer(const int64_t positionUs) {
  static_cast<void>(positionUs);
}

} // namespace coral
