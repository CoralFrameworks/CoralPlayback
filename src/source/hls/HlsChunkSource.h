#ifndef CORAL_PLAYBACK_SOURCE_HLS_CHUNK_SOURCE_H
#define CORAL_PLAYBACK_SOURCE_HLS_CHUNK_SOURCE_H

#include <coral/source/hls/HlsPlaylist.h>

#include <cstdint>
#include <string>
#include <vector>

namespace coral {

/** One media segment selected by an HLS chunk source. */
struct HlsChunk final {
  std::string uri;
  int64_t startTimeUs = 0;
  int64_t durationUs = 0;
  size_t index = 0;
  HlsKey key;
  int64_t rangeStart = -1;
  int64_t rangeLength = -1;
  DrmInitData drmInitData;
  bool discontinuity = false;
  /** The zero-based part index, or -1 when this is a full segment. */
  int partIndex = -1;
};

/**
 * The segment sequence of one HLS variant.
 *
 * <p>It is the C++ counterpart of ExoPlayer's HlsChunkSource at the level the player needs: it
 * knows which segment is next and where that segment starts on the period timeline. A variant switch
 * replaces the chunk source of the wrapper; the wrapper keeps its SampleQueues.
 */
class HlsChunkSource final {
public:
  HlsChunkSource(std::vector<HlsSegment> segments, int64_t startTimeUs = 0);

  [[nodiscard]] bool hasNext() const { return nextIndex < chunks.size(); }
  [[nodiscard]] const HlsChunk& peek() const { return current; }
  [[nodiscard]] HlsChunk next();

  /** Moves to the segment that contains @p positionUs. */
  void seekTo(int64_t positionUs);

  [[nodiscard]] int64_t getDurationUs() const { return durationUs; }
  [[nodiscard]] size_t getSegmentCount() const { return segments.size(); }

  /** Appends newly discovered live segments without disturbing the read position. */
  void appendSegments(std::vector<HlsSegment> newSegments);

  /**
   * Appends the parts that a live playlist added to a segment that is already known.
   *
   * <p>An LL-HLS media playlist keeps the same EXT-X-MEDIA-SEQUENCE while it publishes more
   * EXT-X-PART entries for that segment. The chunk source must extend the chunk list in place;
   * rewriting the segment would move the read position of the parts that were already queued.
   */
  void appendParts(const HlsSegment& updatedSegment);

private:
  std::vector<HlsSegment> segments;
  std::vector<HlsChunk> chunks;
  size_t nextIndex = 0;
  void appendChunksForSegment(const HlsSegment& segment, int64_t startTimeUs);
  HlsChunk current;
  int64_t durationUs = 0;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_HLS_CHUNK_SOURCE_H
