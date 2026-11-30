#include <coral/source/chunk/Chunk.h>

#include <utility>

namespace coral {

Chunk::Chunk(std::string uri,
    const int64_t rangeStart,
    const int64_t rangeLength,
    const DataType type,
    std::shared_ptr<MediaFormat> trackFormat,
    const int64_t startTimeUs,
    const int64_t endTimeUs,
    const int64_t loadTaskId) noexcept
    : uri_(std::move(uri)),
      rangeStart_(rangeStart),
      rangeLength_(rangeLength),
      type_(type),
      trackFormat_(std::move(trackFormat)),
      startTimeUs_(startTimeUs),
      endTimeUs_(endTimeUs),
      loadTaskId_(loadTaskId) {
}

} // namespace coral
