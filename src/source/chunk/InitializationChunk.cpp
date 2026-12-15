#include <coral/source/chunk/InitializationChunk.h>

#include <coral/extractor/DefaultExtractorInput.h>

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace coral {

InitializationChunk::InitializationChunk(std::string uri,
    const int64_t rangeStart,
    const int64_t rangeLength,
    std::shared_ptr<MediaFormat> trackFormat,
    const int64_t loadTaskId,
    std::shared_ptr<ChunkExtractor> chunkExtractor,
    AVDataSourceFactory dataSourceFactory) noexcept
    : BaseMediaChunk(std::move(uri), rangeStart, rangeLength, std::move(trackFormat), 0, 0,
          Definitions::kTimeUnset, Definitions::kTimeUnset, -1, loadTaskId,
          std::move(chunkExtractor)),
      dataSourceFactory_(std::move(dataSourceFactory)) {
}

void InitializationChunk::cancelLoad() {
  loadCanceled_.store(true, std::memory_order_release);
}

void InitializationChunk::load() {
  loadCanceled_.store(false, std::memory_order_release);
  loadCompleted_ = false;
  loadErrorMessage_.clear();
  bytesLoaded_ = 0;

  if (chunkExtractor_ == nullptr) {
    loadErrorMessage_ = "chunk extractor is null";
    throw std::runtime_error(loadErrorMessage_);
  }
  if (output_ == nullptr) {
    loadErrorMessage_ = "chunk extractor output is not set";
    throw std::runtime_error(loadErrorMessage_);
  }
  if (dataSourceFactory_ == nullptr) {
    loadErrorMessage_ = "data source factory is null";
    throw std::runtime_error(loadErrorMessage_);
  }

  auto dataSource = dataSourceFactory_(uri_);
  if (dataSource == nullptr || !dataSource->open(uri_)) {
    loadErrorMessage_ = "could not open " + uri_;
    throw std::runtime_error(loadErrorMessage_);
  }

  chunkExtractor_->init(*output_, Definitions::kTimeUnset, Definitions::kTimeUnset);
  auto input = std::make_shared<AVDefaultExtractorInput>(dataSource,
      static_cast<long>(std::max<int64_t>(0, rangeStart_)));
  try {
    while (!loadCanceled_.load(std::memory_order_acquire) && chunkExtractor_->read(*input)) {
    }
  } catch (...) {
    dataSource->close();
    loadErrorMessage_ = "initialization extraction failed";
    throw;
  }
  bytesLoaded_ = input->getPosition() - std::max<int64_t>(0, rangeStart_);
  dataSource->close();
  loadCompleted_ = !loadCanceled_.load(std::memory_order_acquire);
}

} // namespace coral
