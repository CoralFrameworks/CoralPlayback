#include <coral/source/chunk/BaseMediaChunk.h>

#include <utility>

namespace coral {

BaseMediaChunk::BaseMediaChunk(std::string uri,
    const int64_t rangeStart,
    const int64_t rangeLength,
    std::shared_ptr<MediaFormat> trackFormat,
    const int64_t startTimeUs,
    const int64_t endTimeUs,
    const int64_t clippedStartTimeUs,
    const int64_t clippedEndTimeUs,
    const int64_t chunkIndex,
    const int64_t loadTaskId,
    std::shared_ptr<ChunkExtractor> chunkExtractor) noexcept
    : MediaChunk(std::move(uri), rangeStart, rangeLength, std::move(trackFormat), startTimeUs,
          endTimeUs, chunkIndex, loadTaskId),
      clippedStartTimeUs_(clippedStartTimeUs),
      clippedEndTimeUs_(clippedEndTimeUs),
      chunkExtractor_(std::move(chunkExtractor)) {
}

} // namespace coral
