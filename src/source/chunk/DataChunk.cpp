#include <coral/source/chunk/DataChunk.h>

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace coral {
namespace {
constexpr size_t kReadSize = 64U * 1024U;
}

DataChunk::DataChunk(std::string uri,
    const int64_t rangeStart,
    const int64_t rangeLength,
    const DataType type,
    std::shared_ptr<MediaFormat> trackFormat,
    const int64_t startTimeUs,
    const int64_t endTimeUs,
    const int64_t loadTaskId,
    AVDataSourceFactory dataSourceFactory) noexcept
    : Chunk(std::move(uri), rangeStart, rangeLength, type, std::move(trackFormat), startTimeUs,
          endTimeUs, loadTaskId),
      dataSourceFactory_(std::move(dataSourceFactory)) {
}

void DataChunk::cancelLoad() {
  loadCanceled_.store(true, std::memory_order_release);
}

void DataChunk::load() {
  loadCanceled_.store(false, std::memory_order_release);
  data_.clear();
  bytesLoaded_ = 0;
  loadErrorMessage_.clear();
  loadCompleted_ = false;

  if (dataSourceFactory_ == nullptr) {
    loadErrorMessage_ = "data source factory is null";
    throw std::runtime_error(loadErrorMessage_);
  }
  if (uri_.empty()) {
    loadErrorMessage_ = "chunk uri is empty";
    throw std::runtime_error(loadErrorMessage_);
  }

  auto dataSource = dataSourceFactory_(uri_);
  if (dataSource == nullptr || !dataSource->open(uri_)) {
    loadErrorMessage_ = "could not open " + uri_;
    throw std::runtime_error(loadErrorMessage_);
  }

  const int64_t start = std::max<int64_t>(0, rangeStart_);
  int64_t remaining = rangeLength_ > 0 ? rangeLength_ : -1;
  std::vector<uint8_t> buffer(kReadSize);
  while (!loadCanceled_.load(std::memory_order_acquire)) {
    const size_t toRead = remaining > 0
        ? static_cast<size_t>(std::min<int64_t>(remaining, static_cast<int64_t>(buffer.size())))
        : buffer.size();
    if (toRead == 0) {
      break;
    }
    const int read = dataSource->readAt(start + static_cast<long>(data_.size()), buffer.data(), 0,
        toRead);
    if (read < 0) {
      dataSource->close();
      loadErrorMessage_ = "read failed for " + uri_;
      throw std::runtime_error(loadErrorMessage_);
    }
    if (read == 0) {
      break;
    }
    data_.insert(data_.end(), buffer.begin(), buffer.begin() + read);
    bytesLoaded_ = static_cast<int64_t>(data_.size());
    if (remaining > 0) {
      remaining -= read;
    }
  }
  dataSource->close();
  if (loadCanceled_.load(std::memory_order_acquire)) {
    data_.clear();
    bytesLoaded_ = 0;
    loadCompleted_ = false;
    return;
  }
  loadCompleted_ = true;
}

} // namespace coral
