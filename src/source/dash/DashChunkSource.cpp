#include <coral/source/dash/DashChunkSource.h>

#include <coral/source/chunk/BundledChunkExtractor.h>
#include <coral/source/chunk/ContainerMediaChunk.h>
#include <coral/source/chunk/InitializationChunk.h>
#include <coral/source/dash/BaseUrlExclusionList.h>
#include <coral/source/dash/DashSegmentIndex.h>
#include <coral/source/dash/EmsgScanningDataSource.h>

#include <algorithm>
#include <utility>

namespace coral {
namespace {

/** Concatenates an HLS/DASH initialization resource with a media resource. */
class PrefixedDataSource final : public AVDataSource {
public:
  PrefixedDataSource(std::string initializationUri, int64_t rangeStart,
      int64_t rangeLength, AVDataSourceFactory factory)
      : initializationUri_(std::move(initializationUri)),
        rangeStart_(rangeStart),
        rangeLength_(rangeLength),
        factory_(std::move(factory)) {
  }

  bool open(const std::string& uri) override {
    uri_ = uri;
    if (factory_ == nullptr) {
      return false;
    }
    auto initialization = factory_(initializationUri_);
    if (initialization == nullptr || !initialization->open(initializationUri_)) {
      return false;
    }
    std::vector<uint8_t> chunk(64U * 1024U);
    long position = rangeStart_ > 0 ? static_cast<long>(rangeStart_) : 0;
    long remaining = rangeLength_ > 0 ? static_cast<long>(rangeLength_) : -1;
    while (remaining != 0) {
      const size_t wanted = remaining < 0
          ? chunk.size()
          : std::min<size_t>(chunk.size(), static_cast<size_t>(remaining));
      const int read = initialization->readAt(position, chunk.data(), 0, wanted);
      if (read <= 0) {
        break;
      }
      initialization_.insert(initialization_.end(), chunk.begin(), chunk.begin() + read);
      position += read;
      if (remaining > 0) {
        remaining -= read;
      }
    }
    initialization->close();
    delegate_ = factory_(uri);
    return delegate_ != nullptr && delegate_->open(uri);
  }

  int readAt(const long position, uint8_t* buffer, const size_t offset,
      const size_t length) override {
    if (position < 0 || buffer == nullptr || length == 0) {
      return 0;
    }
    size_t copied = 0;
    if (position < static_cast<long>(initialization_.size())) {
      const size_t available = initialization_.size() - static_cast<size_t>(position);
      const size_t amount = std::min(length, available);
      std::copy(initialization_.begin() + position,
          initialization_.begin() + position + static_cast<std::ptrdiff_t>(amount),
          buffer + offset);
      copied = amount;
    }
    if (copied < length && delegate_ != nullptr) {
      const long delegatePosition = position + static_cast<long>(copied) -
          static_cast<long>(initialization_.size());
      const int read = delegate_->readAt(delegatePosition, buffer, offset + copied,
          length - copied);
      if (read > 0) {
        copied += static_cast<size_t>(read);
      }
    }
    return static_cast<int>(copied);
  }

  [[nodiscard]] long getLength() const override {
    if (delegate_ == nullptr || delegate_->getLength() < 0) {
      return -1;
    }
    return static_cast<long>(initialization_.size()) + delegate_->getLength();
  }
  [[nodiscard]] const std::string& getUri() const override { return uri_; }
  void close() override {
    if (delegate_ != nullptr) {
      delegate_->close();
    }
  }
  [[nodiscard]] bool isOpen() const override {
    return delegate_ != nullptr && delegate_->isOpen();
  }

private:
  std::string initializationUri_;
  int64_t rangeStart_ = -1;
  int64_t rangeLength_ = -1;
  AVDataSourceFactory factory_;
  std::vector<uint8_t> initialization_;
  std::shared_ptr<AVDataSource> delegate_;
  std::string uri_;
};

/** Tries each BaseURL alternative when opening a media/init resource. */
class BaseUrlFallbackDataSource final : public AVDataSource {
public:
  BaseUrlFallbackDataSource(std::vector<std::string> baseUrls,
      AVDataSourceFactory factory,
      std::shared_ptr<BaseUrlExclusionList> exclusionList = nullptr)
      : baseUrls_(std::move(baseUrls)),
        factory_(std::move(factory)),
        exclusionList_(std::move(exclusionList)) {
  }

  bool open(const std::string& uri) override {
    uri_ = uri;
    const std::string firstBase = baseUrls_.empty() ? std::string() : baseUrls_.front();
    candidates_.clear();
    candidateBaseIndexes_.clear();
    for (size_t baseIndex = 0; baseIndex < baseUrls_.size(); ++baseIndex) {
      const auto& base = baseUrls_[baseIndex];
      if (exclusionList_ != nullptr && exclusionList_->isExcluded(base)) {
        continue;
      }
      std::string candidate = uri;
      if (!firstBase.empty() && uri.rfind(firstBase, 0) == 0) {
        candidate = base + uri.substr(firstBase.size());
      }
      candidates_.push_back(candidate);
      candidateBaseIndexes_.push_back(baseIndex);
    }
    if (candidates_.empty() && exclusionList_ != nullptr) {
      exclusionList_->clear();
      return open(uri);
    }
    for (size_t index = 0; index < candidates_.size(); ++index) {
      if (openCandidate(index)) {
        return true;
      }
    }
    return false;
  }

  int readAt(const long position, uint8_t* buffer, const size_t offset,
      const size_t length) override {
    while (delegate_ != nullptr) {
      try {
        const int read = delegate_->readAt(position, buffer, offset, length);
        if (read >= 0) {
          return read;
        }
      } catch (...) {
        // The current BaseURL failed mid-read; try the next alternative below.
      }
      if (currentCandidate_ + 1 >= candidates_.size()) {
        return 0;
      }
      ++currentCandidate_;
      if (!openCandidate(currentCandidate_)) {
        return 0;
      }
    }
    return 0;
  }
  [[nodiscard]] long getLength() const override {
    return delegate_ != nullptr ? delegate_->getLength() : -1;
  }
  [[nodiscard]] const std::string& getUri() const override { return uri_; }
  void close() override {
    if (delegate_ != nullptr) {
      delegate_->close();
    }
  }
  [[nodiscard]] bool isOpen() const override {
    return delegate_ != nullptr && delegate_->isOpen();
  }

private:
  bool openCandidate(size_t index) {
    if (index >= candidates_.size()) {
      return false;
    }
    currentCandidate_ = index;
    auto source = factory_ != nullptr ? factory_(candidates_[index]) : nullptr;
    if (source == nullptr || !source->open(candidates_[index])) {
      delegate_.reset();
      if (exclusionList_ != nullptr && index < candidateBaseIndexes_.size()) {
        exclusionList_->exclude(baseUrls_[candidateBaseIndexes_[index]]);
      }
      return false;
    }
    delegate_ = std::move(source);
    return true;
  }

  std::vector<std::string> baseUrls_;
  AVDataSourceFactory factory_;
  std::shared_ptr<BaseUrlExclusionList> exclusionList_;
  std::vector<std::string> candidates_;
  std::vector<size_t> candidateBaseIndexes_;
  size_t currentCandidate_ = 0;
  std::shared_ptr<AVDataSource> delegate_;
  std::string uri_;
};

AVDataSourceFactory fallbackFactory(std::vector<std::string> baseUrls,
    const AVDataSourceFactory& factory) {
  if (baseUrls.size() <= 1 || factory == nullptr) {
    return factory;
  }
  return [baseUrls = std::move(baseUrls), factory,
             exclusionList = std::make_shared<BaseUrlExclusionList>()](const std::string&) {
    return std::shared_ptr<AVDataSource>(
        std::make_shared<BaseUrlFallbackDataSource>(baseUrls, factory, exclusionList));
  };
}

std::shared_ptr<DashSegmentIndex> makeSegmentIndex(const DashRepresentation& representation) {
  std::vector<int64_t> starts = representation.segmentStartTimesUs;
  std::vector<int64_t> durations = representation.segmentDurationsUs;
  if (starts.empty()) {
    int64_t startUs = 0;
    starts.reserve(representation.segmentUrls.size());
    durations.reserve(representation.segmentUrls.size());
    for (size_t i = 0; i < representation.segmentUrls.size(); ++i) {
      starts.push_back(startUs);
      const int64_t durationUs =
          i < representation.segmentDurationsUs.size() && representation.segmentDurationsUs[i] > 0
              ? representation.segmentDurationsUs[i]
              : (representation.timescale > 0 && representation.segmentDuration > 0
                     ? representation.segmentDuration * 1'000'000 / representation.timescale
                     : 1'000'000);
      durations.push_back(durationUs);
      startUs += durationUs;
    }
  }
  return std::make_shared<VectorDashSegmentIndex>(std::move(starts), std::move(durations));
}

AVDataSourceFactory prefixedFactory(const std::string& initializationUri,
    int64_t rangeStart, int64_t rangeLength, const AVDataSourceFactory& factory) {
  if (initializationUri.empty() || factory == nullptr) {
    return factory;
  }
  return [initializationUri, rangeStart, rangeLength, factory](const std::string&) {
    return std::shared_ptr<AVDataSource>(
        std::make_shared<PrefixedDataSource>(initializationUri, rangeStart, rangeLength, factory));
  };
}

} // namespace

DashChunkSource::DashChunkSource(DashRepresentation representation,
    AVDataSourceFactory dataSourceFactory)
    : representations_{std::move(representation)},
      dataSourceFactory_(std::move(dataSourceFactory)) {
  buildChunks();
}

DashChunkSource::DashChunkSource(std::vector<DashRepresentation> representations,
    AVDataSourceFactory dataSourceFactory)
    : representations_(std::move(representations)),
      dataSourceFactory_(std::move(dataSourceFactory)) {
  buildChunks();
}

void DashChunkSource::buildChunks() {
  chunksByRepresentation_.clear();
  chunksByRepresentation_.reserve(representations_.size());
  segmentIndexes_.clear();
  segmentIndexes_.reserve(representations_.size());
  for (const auto& representation : representations_) {
    std::vector<std::shared_ptr<Chunk>> chunks;
    // The extractor is stateful: the initialization chunk parses moov, and every media chunk
    // continues from that state. Creating one extractor per .m4s loses the moov entirely.
    auto chunkExtractor = std::make_shared<BundledChunkExtractor>();
    const bool sameCmafResource = !representation.initializationUrl.empty() &&
        !representation.segmentUrls.empty() &&
        representation.initializationUrl == representation.segmentUrls.front();
    // For a single CMAF file the initialization chunk feeds moov into this shared extractor and
    // each media chunk carries only its own range. Separate init/media resources keep the
    // per-chunk init prefix that the older DASH path relies on.
    const auto prefixed = prefixedFactory(representation.initializationUrl,
        representation.initializationRangeStart, representation.initializationRangeLength,
        dataSourceFactory_);
    auto mediaFactory = fallbackFactory(representation.baseUrls,
        sameCmafResource ? dataSourceFactory_ : prefixed);
    if (emsgHandler_ != nullptr) {
      const auto inner = mediaFactory;
      const auto handler = emsgHandler_;
      mediaFactory = [inner, handler](const std::string&) {
        return std::shared_ptr<AVDataSource>(
            std::make_shared<EmsgScanningDataSource>(inner, handler));
      };
    }
    int64_t index = 0;
    if (!representation.initializationUrl.empty()) {
      chunks.push_back(std::make_shared<InitializationChunk>(representation.initializationUrl,
          representation.initializationRangeStart, representation.initializationRangeLength,
          nullptr, 10'000 + index++, chunkExtractor, dataSourceFactory_));
    }
    int64_t startUs = 0;
    for (size_t i = 0; i < representation.segmentUrls.size(); ++i) {
      if (i < representation.segmentStartTimesUs.size()) {
        startUs = representation.segmentStartTimesUs[i];
      }
      const int64_t durationUs = i < representation.segmentDurationsUs.size()
          ? representation.segmentDurationsUs[i]
          : 1'000'000;
      const int64_t rangeStart = i < representation.segmentRangeStarts.size()
          ? representation.segmentRangeStarts[i]
          : -1;
      const int64_t rangeLength = i < representation.segmentRangeLengths.size()
          ? representation.segmentRangeLengths[i]
          : -1;
      chunks.push_back(std::make_shared<ContainerMediaChunk>(representation.segmentUrls[i],
          rangeStart, rangeLength, nullptr, startUs, startUs + durationUs,
          Definitions::kTimeUnset, Definitions::kTimeUnset, static_cast<int64_t>(i),
          10'000 + index++, sameCmafResource
              ? chunkExtractor
              : std::make_shared<BundledChunkExtractor>(), mediaFactory));
      startUs += durationUs;
    }
    chunksByRepresentation_.push_back(std::move(chunks));
    segmentIndexes_.push_back(makeSegmentIndex(representation));
  }
  activeRepresentation_ = 0;
  nextIndex_ = 0;
}

void DashChunkSource::updateRepresentations(std::vector<DashRepresentation> representations) {
  const size_t active = activeRepresentation_;
  const size_t next = nextIndex_;
  representations_ = std::move(representations);
  buildChunks();
  activeRepresentation_ = std::min(active, representations_.empty() ? size_t{0} : representations_.size() - 1);
  nextIndex_ = std::min(next, getChunkCount());
}

bool DashChunkSource::selectRepresentation(const size_t index) {
  return selectRepresentation(index, 0);
}

bool DashChunkSource::selectRepresentation(const size_t index, const int64_t positionUs) {
  if (index >= chunksByRepresentation_.size()) {
    return false;
  }
  activeRepresentation_ = index;
  nextIndex_ = 0;
  const auto& representation = representations_[index];
  const size_t initializationChunks =
      representation.initializationUrl.empty() ? 0U : 1U;
  if (index < segmentIndexes_.size() && segmentIndexes_[index] != nullptr) {
    const int segment = segmentIndexes_[index]->getSegmentNum(positionUs);
    if (segment >= 0) {
      nextIndex_ = initializationChunks + static_cast<size_t>(segment);
    }
  } else if (!representation.segmentStartTimesUs.empty()) {
    size_t segment = 0;
    for (size_t i = 0; i < representation.segmentStartTimesUs.size(); ++i) {
      if (representation.segmentStartTimesUs[i] <= positionUs) {
        segment = i;
      } else {
        break;
      }
    }
    nextIndex_ = initializationChunks + segment;
  }
  return true;
}

size_t DashChunkSource::getChunkCount() const {
  return activeRepresentation_ < chunksByRepresentation_.size()
      ? chunksByRepresentation_[activeRepresentation_].size()
      : 0;
}

std::unique_ptr<MediaChunkIterator> DashChunkSource::newChunkIterator() const {
  if (activeRepresentation_ >= representations_.size()) {
    return std::make_unique<VectorMediaChunkIterator>(std::vector<int64_t>{},
        std::vector<int64_t>{});
  }
  const auto& representation = representations_[activeRepresentation_];
  std::vector<int64_t> starts;
  std::vector<int64_t> ends;
  starts.reserve(representation.segmentStartTimesUs.size());
  ends.reserve(representation.segmentStartTimesUs.size());
  for (size_t index = 0; index < representation.segmentStartTimesUs.size(); ++index) {
    const int64_t start = representation.segmentStartTimesUs[index];
    const int64_t duration = index < representation.segmentDurationsUs.size()
        ? representation.segmentDurationsUs[index]
        : 0;
    starts.push_back(start);
    ends.push_back(start + duration);
  }
  return std::make_unique<VectorMediaChunkIterator>(std::move(starts), std::move(ends));
}

int64_t DashChunkSource::getAdjustedSeekPositionUs(const int64_t positionUs) {
  if (activeRepresentation_ >= representations_.size()) {
    return positionUs;
  }
  int64_t selected = 0;
  if (activeRepresentation_ < segmentIndexes_.size() &&
      segmentIndexes_[activeRepresentation_] != nullptr) {
    const int segment = segmentIndexes_[activeRepresentation_]->getSegmentNum(positionUs);
    if (segment >= 0) {
      const int64_t start = segmentIndexes_[activeRepresentation_]->getTimeUs(segment);
      if (start >= 0) {
        selected = start;
      }
    }
    return selected;
  }
  const auto& representation = representations_[activeRepresentation_];
  for (const int64_t start : representation.segmentStartTimesUs) {
    if (start <= positionUs) {
      selected = start;
    } else {
      break;
    }
  }
  return selected;
}

int DashChunkSource::getPreferredQueueSize(
    const int64_t,
    const std::vector<std::shared_ptr<MediaChunk>>&) {
  return static_cast<int>(getChunkCount());
}

bool DashChunkSource::shouldCancelLoad(
    const int64_t,
    const std::shared_ptr<Chunk>&,
    const std::vector<std::shared_ptr<MediaChunk>>&) {
  return false;
}

void DashChunkSource::getNextChunk(const LoadingInfo& loadingInfo,
    const int64_t,
    const std::vector<std::shared_ptr<MediaChunk>>&,
    ChunkHolder& out) {
  if (emsgHandler_ != nullptr) {
    emsgHandler_->onPlaybackPosition(loadingInfo.playbackPositionUs);
  }
  out.clear();
  if (activeRepresentation_ >= chunksByRepresentation_.size() ||
      nextIndex_ >= chunksByRepresentation_[activeRepresentation_].size()) {
    out.endOfStream = true;
    return;
  }
  out.chunk = chunksByRepresentation_[activeRepresentation_][nextIndex_++];
}

void DashChunkSource::onChunkLoadCompleted(const std::shared_ptr<Chunk>& chunk) {
  static_cast<void>(chunk);
}

bool DashChunkSource::onChunkLoadError(const std::shared_ptr<Chunk>&,
    bool,
    const LoadErrorHandlingPolicy::LoadErrorInfo&,
    LoadErrorHandlingPolicy&) {
  return false;
}

void DashChunkSource::release() {
  chunksByRepresentation_.clear();
  representations_.clear();
  nextIndex_ = 0;
  activeRepresentation_ = 0;
}

} // namespace coral
