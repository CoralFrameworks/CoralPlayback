#include "SsLiveChunkSource.h"

#include <coral/source/chunk/ContainerMediaChunk.h>

#include <algorithm>
#include <utility>

namespace coral {
namespace {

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

SsLiveChunkSource::SsLiveChunkSource(std::vector<SsLiveVariant> variants,
    AVDataSourceFactory dataSourceFactory)
    : variants_(std::move(variants)),
      dataSourceFactory_(std::move(dataSourceFactory)) {
  buildChunks();
}

SsLiveChunkSource::~SsLiveChunkSource() {
  release();
}

void SsLiveChunkSource::buildChunks() {
  queues_.clear();
  chunks_.clear();
  queues_.reserve(variants_.size());
  chunks_.reserve(variants_.size());
  for (auto& variant : variants_) {
    auto queue = std::make_shared<SsLiveFragmentQueue>();
    std::vector<std::string> initialUris;
    initialUris.reserve(variant.fragments.size());
    for (const auto& fragment : variant.fragments) {
      initialUris.push_back(fragment.uri);
    }
    queue->append(initialUris);
    queues_.push_back(queue);
    auto extractor = std::make_shared<BundledChunkExtractor>();
    auto sourceFactory = dataSourceFactory_;
    std::vector<uint8_t> initialization = variant.initializationData;
    auto factory = [queue, initialization, sourceFactory](const std::string&) {
      return std::shared_ptr<AVDataSource>(
          std::make_shared<SsLiveDataSource>(queue, initialization, sourceFactory));
    };
    chunks_.push_back(std::make_shared<ContainerMediaChunk>("smooth://live", -1, -1, nullptr,
        0, 120'000'000, 0, 120'000'000, static_cast<int64_t>(chunks_.size()),
        10'000 + static_cast<int64_t>(chunks_.size()), extractor, factory));
  }
}

bool SsLiveChunkSource::selectRepresentation(const size_t index) {
  return selectRepresentation(index, 0);
}

bool SsLiveChunkSource::selectRepresentation(const size_t index, const int64_t positionUs) {
  static_cast<void>(positionUs);
  std::lock_guard<std::mutex> lock(mutex_);
  if (index >= chunks_.size()) {
    return false;
  }
  activeVariant_ = index;
  nextIndex_ = 0;
  return true;
}

void SsLiveChunkSource::appendFragments(const size_t variantIndex,
    const std::vector<HlsSegment>& fragments) {
  if (variantIndex >= variants_.size() || variantIndex >= queues_.size()) {
    return;
  }
  std::vector<std::string> fresh;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    auto& variant = variants_[variantIndex];
    for (const auto& fragment : fragments) {
      const bool duplicate = std::any_of(variant.fragments.begin(), variant.fragments.end(),
          [&fragment](const HlsSegment& existing) { return existing.uri == fragment.uri; });
      if (duplicate) {
        continue;
      }
      fresh.push_back(fragment.uri);
      variant.fragments.push_back(fragment);
    }
  }
  if (!fresh.empty()) {
    queues_[variantIndex]->append(fresh);
    if (chunkAvailableCallback_) {
      chunkAvailableCallback_();
    }
  }
}

int64_t SsLiveChunkSource::getAdjustedSeekPositionUs(const int64_t) {
  return 0;
}

int SsLiveChunkSource::getPreferredQueueSize(
    const int64_t,
    const std::vector<std::shared_ptr<MediaChunk>>&) {
  return static_cast<int>(chunks_.size());
}

bool SsLiveChunkSource::shouldCancelLoad(
    const int64_t,
    const std::shared_ptr<Chunk>&,
    const std::vector<std::shared_ptr<MediaChunk>>&) {
  return false;
}

void SsLiveChunkSource::getNextChunk(const LoadingInfo&,
    const int64_t,
    const std::vector<std::shared_ptr<MediaChunk>>&,
    ChunkHolder& out) {
  std::lock_guard<std::mutex> lock(mutex_);
  out.clear();
  if (activeVariant_ >= chunks_.size() || nextIndex_ > 0) {
    out.endOfStream = true;
    return;
  }
  out.chunk = chunks_[activeVariant_];
  ++nextIndex_;
}

void SsLiveChunkSource::onChunkLoadCompleted(const std::shared_ptr<Chunk>&) {}

bool SsLiveChunkSource::onChunkLoadError(const std::shared_ptr<Chunk>&,
    bool,
    const LoadErrorHandlingPolicy::LoadErrorInfo&,
    LoadErrorHandlingPolicy&) {
  return false;
}

void SsLiveChunkSource::release() {
  for (const auto& queue : queues_) {
    if (queue != nullptr) {
      queue->stop();
    }
  }
  queues_.clear();
  chunks_.clear();
  variants_.clear();
  nextIndex_ = 0;
  activeVariant_ = 0;
}

} // namespace coral
