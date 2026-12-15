#include <coral/source/chunk/ContainerMediaChunk.h>

#include <coral/extractor/DefaultExtractorInput.h>

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

namespace coral {

ContainerMediaChunk::ContainerMediaChunk(std::string uri,
    const int64_t rangeStart,
    const int64_t rangeLength,
    std::shared_ptr<MediaFormat> trackFormat,
    const int64_t startTimeUs,
    const int64_t endTimeUs,
    const int64_t clippedStartTimeUs,
    const int64_t clippedEndTimeUs,
    const int64_t chunkIndex,
    const int64_t loadTaskId,
    std::shared_ptr<ChunkExtractor> chunkExtractor,
    AVDataSourceFactory dataSourceFactory,
    const int64_t sampleOffsetUs) noexcept
    : BaseMediaChunk(std::move(uri), rangeStart, rangeLength, std::move(trackFormat), startTimeUs,
          endTimeUs, clippedStartTimeUs, clippedEndTimeUs, chunkIndex, loadTaskId,
          std::move(chunkExtractor)),
      dataSourceFactory_(std::move(dataSourceFactory)),
      sampleOffsetUs_(sampleOffsetUs) {
}

void ContainerMediaChunk::cancelLoad() {
  loadCanceled_.store(true, std::memory_order_release);
}

void ContainerMediaChunk::load() {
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

  chunkExtractor_->init(*output_, clippedStartTimeUs_, clippedEndTimeUs_);
  if (sampleOffsetUs_ != std::numeric_limits<int64_t>::min()) {
    chunkExtractor_->seek(0, sampleOffsetUs_);
  }
  auto input = std::make_shared<AVDefaultExtractorInput>(dataSource,
      static_cast<long>(std::max<int64_t>(0, rangeStart_)));
  try {
    while (!loadCanceled_.load(std::memory_order_acquire) && chunkExtractor_->read(*input)) {
    }
  } catch (...) {
    dataSource->close();
    loadErrorMessage_ = "chunk extraction failed";
    throw;
  }
  bytesLoaded_ = input->getPosition() - std::max<int64_t>(0, rangeStart_);
  dataSource->close();
  loadCompleted_ = !loadCanceled_.load(std::memory_order_acquire);
}

} // namespace coral
