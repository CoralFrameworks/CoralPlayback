#include "SsChunkSource.h"

#include <algorithm>

namespace coral {

SsChunkSource::SsChunkSource(SmoothStreamIndex stream) : stream_(std::move(stream)) {}

void SsChunkSource::selectQuality(const size_t qualityIndex) {
  if (qualityIndex < stream_.qualities.size()) {
    selectedQuality_ = qualityIndex;
  }
}

SsChunk SsChunkSource::getChunk(const size_t chunkIndex) const {
  SsChunk chunk;
  if (chunkIndex >= stream_.fragments.size()) {
    return chunk;
  }
  chunk.uri = stream_.buildRequestUri(selectedQuality_, chunkIndex);
  chunk.startTimeUs = stream_.getChunkStartUs(chunkIndex);
  chunk.durationUs = stream_.getChunkDurationUs(chunkIndex);
  return chunk;
}

size_t SsChunkSource::getChunkIndexForTime(const int64_t timeUs) const {
  if (stream_.fragments.empty()) {
    return 0;
  }
  if (timeUs <= 0) {
    return 0;
  }
  for (size_t i = 0; i < stream_.fragments.size(); ++i) {
    const int64_t start = stream_.getChunkStartUs(i);
    if (timeUs < start + stream_.getChunkDurationUs(i)) {
      return i;
    }
  }
  return stream_.fragments.size();
}

} // namespace coral
