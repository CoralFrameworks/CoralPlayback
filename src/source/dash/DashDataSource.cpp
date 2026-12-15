#include "DashDataSource.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace coral {
namespace {

constexpr size_t kReadChunkSize = 64U * 1024U;

bool isVideo(const DashRepresentation& representation) {
  return representation.mimeType.rfind("video/", 0) == 0;
}

bool isAudio(const DashRepresentation& representation) {
  return representation.mimeType.rfind("audio/", 0) == 0;
}

} // namespace

DashDataSource::DashDataSource(std::string mpdUrl,
    AVDataSourceFactory dataSourceFactory,
    const int64_t preferredBandwidth)
    : mpdUrl_(std::move(mpdUrl)),
      dataSourceFactory_(dataSourceFactory != nullptr ? std::move(dataSourceFactory)
                                                      : createDefaultDataSourceFactory()),
      preferredBandwidth_(preferredBandwidth) {
}

DashDataSource::DashDataSource(DashRepresentation representation,
    AVDataSourceFactory dataSourceFactory)
    : dataSourceFactory_(dataSourceFactory != nullptr ? std::move(dataSourceFactory)
                                                      : createDefaultDataSourceFactory()),
      representation_(std::move(representation)),
      representationProvided_(true) {
}

std::vector<uint8_t> DashDataSource::readAll(const std::string& url) const {
  if (dataSourceFactory_ == nullptr) {
    return {};
  }
  auto dataSource = dataSourceFactory_(url);
  if (dataSource == nullptr || !dataSource->open(url)) {
    return {};
  }
  const long length = dataSource->getLength();
  std::vector<uint8_t> data;
  if (length > 0) {
    data.reserve(static_cast<size_t>(length));
  }
  std::vector<uint8_t> chunk(kReadChunkSize);
  long position = 0;
  while (true) {
    const int read = dataSource->readAt(position, chunk.data(), 0, chunk.size());
    if (read < 0) {
      dataSource->close();
      return {};
    }
    if (read == 0) {
      break;
    }
    data.insert(data.end(), chunk.begin(), chunk.begin() + read);
    position += read;
    if (length > 0 && position >= length) {
      break;
    }
  }
  dataSource->close();
  return data;
}

std::vector<uint8_t> DashDataSource::readPlaylist() const {
  return readAll(mpdUrl_);
}

bool DashDataSource::open(const std::string& uri) {
  static_cast<void>(uri);
  if (!representationProvided_) {
    const std::vector<uint8_t> data = readPlaylist();
    if (data.empty()) {
      return false;
    }
    manifest_ = DashManifestParser::parse(mpdUrl_, std::string(data.begin(), data.end()));
    if (manifest_.representations.empty()) {
      return false;
    }
  }

  if (!representationProvided_) {
  const DashRepresentation* selected = nullptr;
  for (const auto& representation : manifest_.representations) {
    if (!isVideo(representation)) {
      continue;
    }
    if (selected == nullptr) {
      selected = &representation;
      continue;
    }
    if (preferredBandwidth_ > 0) {
      const int64_t selectedDistance = selected->bandwidth > preferredBandwidth_
                                           ? selected->bandwidth - preferredBandwidth_
                                           : preferredBandwidth_ - selected->bandwidth;
      const int64_t distance = representation.bandwidth > preferredBandwidth_
                                   ? representation.bandwidth - preferredBandwidth_
                                   : preferredBandwidth_ - representation.bandwidth;
      if (distance < selectedDistance) {
        selected = &representation;
      }
    } else if (representation.bandwidth > selected->bandwidth) {
      selected = &representation;
    }
  }
  if (selected == nullptr) {
    for (const auto& representation : manifest_.representations) {
      if (isAudio(representation)) {
        selected = &representation;
        break;
      }
    }
  }
  if (selected == nullptr) {
    return false;
  }
  representation_ = *selected;

  }

  buffer_.clear();
  loadedSegments_ = 0;
  if (!representation_.initializationUrl.empty()) {
    buffer_ = readAll(representation_.initializationUrl);
    if (buffer_.empty()) {
      return false;
    }
  }
  for (const auto& segmentUrl : representation_.segmentUrls) {
    std::vector<uint8_t> segment = readAll(segmentUrl);
    if (segment.empty()) {
      return false;
    }
    buffer_.insert(buffer_.end(), segment.begin(), segment.end());
  }
  loadedSegments_ = representation_.segmentUrls.size();
  open_ = true;
  return true;
}

void DashDataSource::ensureLoaded(const size_t required) {
  while (buffer_.size() < required && loadedSegments_ < representation_.segmentUrls.size()) {
    std::vector<uint8_t> segment = readAll(representation_.segmentUrls[loadedSegments_]);
    if (segment.empty()) {
      loadedSegments_ = representation_.segmentUrls.size();
      break;
    }
    buffer_.insert(buffer_.end(), segment.begin(), segment.end());
    ++loadedSegments_;
  }
}

int DashDataSource::readAt(const long position, uint8_t* buffer, const size_t offset, const size_t length) {
  if (!open_ || position < 0 || buffer == nullptr || length == 0) {
    return 0;
  }
  const size_t start = static_cast<size_t>(position);
  if (start > std::numeric_limits<size_t>::max() - length) {
    return -1;
  }
  ensureLoaded(start + length);
  if (start >= buffer_.size()) {
    return 0;
  }
  const size_t available = std::min(length, buffer_.size() - start);
  std::copy(buffer_.begin() + start, buffer_.begin() + start + available,
            buffer + offset);
  return static_cast<int>(available);
}

long DashDataSource::getLength() const {
  if (loadedSegments_ < representation_.segmentUrls.size()) {
    return -1;
  }
  return static_cast<long>(buffer_.size());
}

} // namespace coral
