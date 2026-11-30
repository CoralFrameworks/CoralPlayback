#include "SsChunkCoreSource.h"

#include <coral/source/chunk/BundledChunkExtractor.h>
#include <coral/source/chunk/ContainerMediaChunk.h>
#include <coral/source/chunk/TimestampAdjuster.h>

#include <algorithm>
#include <utility>

namespace coral {
namespace {

class SsPrefixedDataSource final : public AVDataSource {
public:
  SsPrefixedDataSource(std::vector<uint8_t> initialization,
      std::shared_ptr<AVDataSource> delegate)
      : initialization_(std::move(initialization)), delegate_(std::move(delegate)) {
  }

  bool open(const std::string& uri) override {
    uri_ = uri;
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
    return delegate_ != nullptr && delegate_->getLength() >= 0
        ? static_cast<long>(initialization_.size()) + delegate_->getLength()
        : -1;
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
  std::vector<uint8_t> initialization_;
  std::shared_ptr<AVDataSource> delegate_;
  std::string uri_;
};


/** Long-lived live data source: blocks until the next fragment URI is published. */
class SsLiveDataSource final : public AVDataSource {
public:
  SsLiveDataSource(std::shared_ptr<SsLiveFragmentQueue> queue,
      std::vector<uint8_t> initialization,
      AVDataSourceFactory factory)
      : queue_(std::move(queue)),
        initialization_(std::move(initialization)),
        factory_(std::move(factory)) {
  }

  bool open(const std::string& uri) override {
    uri_ = uri;
    data_ = initialization_;
    nextFragment_ = 0;
    return true;
  }

  int readAt(const long position, uint8_t* buffer, const size_t offset,
      const size_t length) override {
    if (position < 0 || buffer == nullptr || length == 0) {
      return 0;
    }
    while (static_cast<size_t>(position) >= data_.size()) {
      std::string fragmentUri;
      if (!queue_->waitFor(nextFragment_, fragmentUri)) {
        break;
      }
      ++nextFragment_;
      auto source = factory_ != nullptr ? factory_(fragmentUri) : nullptr;
      if (source == nullptr || !source->open(fragmentUri)) {
        continue;
      }
      std::vector<uint8_t> temp(64U * 1024U);
      long fragmentPosition = 0;
      while (true) {
        const int read = source->readAt(fragmentPosition, temp.data(), 0, temp.size());
        if (read <= 0) {
          break;
        }
        data_.insert(data_.end(), temp.begin(), temp.begin() + read);
        fragmentPosition += read;
      }
      source->close();
    }
    if (static_cast<size_t>(position) >= data_.size()) {
      return 0;
    }
    const size_t available = data_.size() - static_cast<size_t>(position);
    const size_t amount = std::min(length, available);
    std::copy(data_.begin() + position,
        data_.begin() + position + static_cast<std::ptrdiff_t>(amount), buffer + offset);
    return static_cast<int>(amount);
  }
  [[nodiscard]] long getLength() const override { return -1; }
  [[nodiscard]] const std::string& getUri() const override { return uri_; }
  void close() override { data_.clear(); }
  [[nodiscard]] bool isOpen() const override { return !data_.empty(); }

private:
  std::shared_ptr<SsLiveFragmentQueue> queue_;
  std::vector<uint8_t> initialization_;
  AVDataSourceFactory factory_;
  std::vector<uint8_t> data_;
  size_t nextFragment_ = 0;
  std::string uri_;
};

} // namespace

SsChunkCoreSource::SsChunkCoreSource(std::vector<uint8_t> initializationData,
    std::vector<HlsSegment> fragments,
    AVDataSourceFactory dataSourceFactory)
    : SsChunkCoreSource(
          std::vector<SsChunkCoreVariant>{{std::move(initializationData), std::move(fragments)}},
          std::move(dataSourceFactory)) {
}

SsChunkCoreSource::SsChunkCoreSource(std::vector<SsChunkCoreVariant> variants,
    AVDataSourceFactory dataSourceFactory,
    bool isLive)
    : variants_(std::move(variants)),
      dataSourceFactory_(std::move(dataSourceFactory)),
      isLive_(isLive) {
  buildChunks();
}

void SsChunkCoreSource::buildChunks() {
  chunksByVariant_.clear();
  chunksByVariant_.reserve(variants_.size());
  extractors_.clear();
  extractors_.reserve(variants_.size());
  for (const auto& variant : variants_) {
    initializations_.push_back(variant.initializationData);
    auto extractor = std::make_shared<BundledChunkExtractor>();
    extractors_.push_back(extractor);
    std::vector<std::shared_ptr<Chunk>> chunks;
    if (isLive_) {
      auto queue = std::make_shared<SsLiveFragmentQueue>();
      std::vector<std::string> initialUris;
      for (const auto& segment : variant.fragments) {
        initialUris.push_back(segment.uri);
      }
      queue->append(initialUris);
      liveQueues_.push_back(queue);
      auto factory = [queue, initialization = variant.initializationData,
                         sourceFactory = dataSourceFactory_](const std::string&) {
        return std::shared_ptr<AVDataSource>(
            std::make_shared<SsLiveDataSource>(queue, initialization, sourceFactory));
      };
      chunks.push_back(std::make_shared<ContainerMediaChunk>("smooth://live", -1, -1, nullptr,
          0, 120'000'000, 0, 120'000'000, 0, 10'000, extractor, factory));
      chunksByVariant_.push_back(std::move(chunks));
      continue;
    }
    int64_t startUs = 0;
    for (size_t i = 0; i < variant.fragments.size(); ++i) {
      const auto& fragment = variant.fragments[i];
      const int64_t fragmentStartUs = fragment.startTimeUs >= 0 ? fragment.startTimeUs : startUs;
      auto factory = [initialization = variant.initializationData,
                         sourceFactory = dataSourceFactory_](const std::string& uri) {
        auto delegate = sourceFactory != nullptr ? sourceFactory(uri) : nullptr;
        if (delegate == nullptr) {
          return delegate;
        }
        if (initialization.empty()) {
          return delegate;
        }
        return std::shared_ptr<AVDataSource>(
            std::make_shared<SsPrefixedDataSource>(initialization, std::move(delegate)));
      };
      auto chunk = std::make_shared<ContainerMediaChunk>(fragment.uri, -1, -1, nullptr,
          fragmentStartUs, fragmentStartUs + fragment.durationUs, Definitions::kTimeUnset,
          Definitions::kTimeUnset, static_cast<int64_t>(i),
          20'000 + static_cast<int64_t>(i), extractor, factory,
          fragmentStartUs);
      chunks.push_back(std::move(chunk));
      startUs = fragmentStartUs + fragment.durationUs;
    }
    chunksByVariant_.push_back(std::move(chunks));
  }
  activeVariant_ = 0;
  nextIndex_ = 0;
}

bool SsChunkCoreSource::selectRepresentation(const size_t index) {
  return selectRepresentation(index, 0);
}

bool SsChunkCoreSource::selectRepresentation(const size_t index, const int64_t positionUs) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (index >= chunksByVariant_.size()) {
    return false;
  }
  activeVariant_ = index;
  nextIndex_ = 0;
  if (positionUs > 0 && index < variants_.size()) {
    int64_t startUs = 0;
    for (size_t i = 0; i < variants_[index].fragments.size(); ++i) {
      const auto& fragment = variants_[index].fragments[i];
      const int64_t fragmentStartUs = fragment.startTimeUs >= 0 ? fragment.startTimeUs : startUs;
      if (fragmentStartUs <= positionUs) {
        nextIndex_ = i;
      } else {
        break;
      }
      startUs = fragmentStartUs + fragment.durationUs;
    }
  }
  return true;
}

void SsChunkCoreSource::appendFragments(const size_t variantIndex,
    const std::vector<HlsSegment>& fragments) {
  bool appended = false;
  {
  std::lock_guard<std::mutex> lock(mutex_);
  if (variantIndex >= variants_.size() || fragments.empty()) {
    return;
  }
  auto& variant = variants_[variantIndex];
  auto& chunks = chunksByVariant_[variantIndex];
  if (isLive_ && variantIndex < liveQueues_.size()) {
    std::vector<std::string> uris;
    for (const auto& fragment : fragments) {
      const bool duplicate = std::any_of(variant.fragments.begin(), variant.fragments.end(),
          [&fragment](const HlsSegment& existing) { return existing.uri == fragment.uri; });
      if (duplicate) {
        continue;
      }
      uris.push_back(fragment.uri);
      variant.fragments.push_back(fragment);
      appended = true;
    }
    liveQueues_[variantIndex]->append(uris);
    if (appended && chunkAvailableCallback_) {
      chunkAvailableCallback_();
    }
    return;
  }
  int64_t startUs = 0;
  for (const auto& segment : variant.fragments) {
    startUs = (segment.startTimeUs >= 0 ? segment.startTimeUs : startUs) + segment.durationUs;
  }
  for (const auto& fragment : fragments) {
    const bool duplicate = std::any_of(chunks.begin(), chunks.end(),
        [&fragment](const std::shared_ptr<Chunk>& chunk) {
          const auto media = std::dynamic_pointer_cast<MediaChunk>(chunk);
          return media != nullptr && media->getUri() == fragment.uri;
        });
    if (duplicate) {
      continue;
    }
    const int64_t fragmentStartUs = fragment.startTimeUs >= 0 ? fragment.startTimeUs : startUs;
    chunks.push_back(std::make_shared<ContainerMediaChunk>(fragment.uri, -1, -1, nullptr,
        fragmentStartUs, fragmentStartUs + fragment.durationUs, fragmentStartUs,
        fragmentStartUs + fragment.durationUs, static_cast<int64_t>(chunks.size()),
        20'000 + static_cast<int64_t>(chunks.size()), extractors_[variantIndex],
        dataSourceFactory_));
    variant.fragments.push_back(fragment);
    startUs = fragmentStartUs + fragment.durationUs;
    appended = true;
  }
  }
  if (appended) {
    if (chunkAvailableCallback_) {
      chunkAvailableCallback_();
    }
  }
}

int64_t SsChunkCoreSource::getAdjustedSeekPositionUs(const int64_t positionUs) {
  std::lock_guard<std::mutex> lock(mutex_);
  int64_t selected = 0;
  const auto& chunks = chunksByVariant_[activeVariant_];
  for (const auto& chunk : chunks) {
    const auto media = std::dynamic_pointer_cast<MediaChunk>(chunk);
    if (media != nullptr && media->getStartTimeUs() <= positionUs) {
      selected = media->getStartTimeUs();
    }
  }
  return selected;
}

int SsChunkCoreSource::getPreferredQueueSize(
    const int64_t,
    const std::vector<std::shared_ptr<MediaChunk>>&) {
  return static_cast<int>(getChunkCount());
}

bool SsChunkCoreSource::shouldCancelLoad(
    const int64_t,
    const std::shared_ptr<Chunk>&,
    const std::vector<std::shared_ptr<MediaChunk>>&) {
  return false;
}

void SsChunkCoreSource::getNextChunk(const LoadingInfo&,
    const int64_t,
    const std::vector<std::shared_ptr<MediaChunk>>&,
    ChunkHolder& out) {
  std::lock_guard<std::mutex> lock(mutex_);
  out.clear();
  if (activeVariant_ >= chunksByVariant_.size() ||
      nextIndex_ >= chunksByVariant_[activeVariant_].size()) {
    out.endOfStream = true;
    return;
  }
  out.chunk = chunksByVariant_[activeVariant_][nextIndex_++];
}

void SsChunkCoreSource::onChunkLoadCompleted(const std::shared_ptr<Chunk>&) {}

bool SsChunkCoreSource::onChunkLoadError(const std::shared_ptr<Chunk>&,
    bool,
    const LoadErrorHandlingPolicy::LoadErrorInfo&,
    LoadErrorHandlingPolicy&) {
  return false;
}

void SsChunkCoreSource::release() {
  for (const auto& queue : liveQueues_) {
    queue->stop();
  }
  liveQueues_.clear();
  chunksByVariant_.clear();
  variants_.clear();
  nextIndex_ = 0;
  activeVariant_ = 0;
}

} // namespace coral
