#ifndef CORAL_PLAYBACK_SOURCE_SMOOTHSTREAMING_SS_CHUNK_SOURCE_H
#define CORAL_PLAYBACK_SOURCE_SMOOTHSTREAMING_SS_CHUNK_SOURCE_H

#include <coral/source/smoothstreaming/SmoothStreamingManifest.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coral {

/** One media fragment of a selected SmoothStreaming quality. */
struct SsChunk final {
  std::string uri;
  int64_t startTimeUs = 0;
  int64_t durationUs = 0;
};

/**
 * The SmoothStreaming counterpart of ExoPlayer's `SsChunkSource`: it owns the manifest chunk
 * timeline of one StreamIndex and builds the URL for the selected QualityLevel.
 */
class SsChunkSource final {
public:
  explicit SsChunkSource(SmoothStreamIndex stream);

  [[nodiscard]] size_t getChunkCount() const { return stream_.fragments.size(); }
  [[nodiscard]] size_t getQualityCount() const { return stream_.qualities.size(); }
  [[nodiscard]] const SmoothStreamIndex& getStream() const { return stream_; }

  void selectQuality(size_t qualityIndex);
  [[nodiscard]] size_t getSelectedQuality() const { return selectedQuality_; }

  [[nodiscard]] SsChunk getChunk(size_t chunkIndex) const;
  /** The index of the chunk that contains the given presentation time, or chunkCount() at the end. */
  [[nodiscard]] size_t getChunkIndexForTime(int64_t timeUs) const;

private:
  SmoothStreamIndex stream_;
  size_t selectedQuality_ = 0;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_SMOOTHSTREAMING_SS_CHUNK_SOURCE_H
