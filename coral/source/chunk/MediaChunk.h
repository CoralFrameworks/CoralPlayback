/*
 * Copyright (C) 2026 The Coral Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
#ifndef CORAL_PLAYBACK_SOURCE_CHUNK_MEDIA_CHUNK_H
#define CORAL_PLAYBACK_SOURCE_CHUNK_MEDIA_CHUNK_H

#include <coral/source/chunk/Chunk.h>

#include <cstdint>
#include <limits>

namespace coral {

class TimestampAdjuster;

/**
 * A chunk that carries media samples.
 *
 * <p>Counterpart of ExoPlayer's
 * {@code androidx.media3.exoplayer.source.chunk.MediaChunk}. The chunk index is the position of
 * the chunk in the representation timeline; {@link #getNextChunkIndex()} lets a source continue
 * after a merged load.
 */
class MediaChunk : public Chunk {
public:
  MediaChunk(std::string uri,
      int64_t rangeStart,
      int64_t rangeLength,
      std::shared_ptr<MediaFormat> trackFormat,
      int64_t startTimeUs,
      int64_t endTimeUs,
      int64_t chunkIndex,
      int64_t loadTaskId) noexcept
      : Chunk(std::move(uri), rangeStart, rangeLength, DataType::kMedia,
            std::move(trackFormat), startTimeUs, endTimeUs, loadTaskId),
        chunkIndex_(chunkIndex) {
  }

  ~MediaChunk() override = default;

  [[nodiscard]] int64_t getChunkIndex() const noexcept { return chunkIndex_; }
  [[nodiscard]] int64_t getNextChunkIndex() const noexcept { return chunkIndex_ + 1; }
  [[nodiscard]] virtual bool isLoadCompleted() const noexcept = 0;
  /** Optional per-chunk timestamp adjuster (HLS discontinuity sequences). */
  [[nodiscard]] virtual std::shared_ptr<TimestampAdjuster> getTimestampAdjuster() const {
    return nullptr;
  }
  /** Offset added to every sample timestamp parsed from this chunk, or TIME_UNSET. */
  [[nodiscard]] virtual int64_t getSampleOffsetUs() const {
    return std::numeric_limits<int64_t>::min();
  }

private:
  int64_t chunkIndex_;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_CHUNK_MEDIA_CHUNK_H
