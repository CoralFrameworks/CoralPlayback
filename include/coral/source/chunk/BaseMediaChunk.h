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
#ifndef CORAL_PLAYBACK_SOURCE_CHUNK_BASE_MEDIA_CHUNK_H
#define CORAL_PLAYBACK_SOURCE_CHUNK_BASE_MEDIA_CHUNK_H

#include <coral/source/chunk/ChunkExtractor.h>
#include <coral/source/chunk/MediaChunk.h>

#include <memory>

namespace coral {

/**
 * Base of a media chunk that is demuxed by a {@link ChunkExtractor}.
 *
 * <p>Counterpart of ExoPlayer's
 * {@code androidx.media3.exoplayer.source.chunk.BaseMediaChunk}. The output is installed by the
 * sample stream before the chunk is loaded; the chunk does not own the output.
 */
class BaseMediaChunk : public MediaChunk {
public:
  BaseMediaChunk(std::string uri,
      int64_t rangeStart,
      int64_t rangeLength,
      std::shared_ptr<MediaFormat> trackFormat,
      int64_t startTimeUs,
      int64_t endTimeUs,
      int64_t clippedStartTimeUs,
      int64_t clippedEndTimeUs,
      int64_t chunkIndex,
      int64_t loadTaskId,
      std::shared_ptr<ChunkExtractor> chunkExtractor) noexcept;

  ~BaseMediaChunk() override = default;

  [[nodiscard]] int64_t getClippedStartTimeUs() const noexcept { return clippedStartTimeUs_; }
  [[nodiscard]] int64_t getClippedEndTimeUs() const noexcept { return clippedEndTimeUs_; }
  [[nodiscard]] const std::shared_ptr<ChunkExtractor>& getChunkExtractor() const noexcept {
    return chunkExtractor_;
  }

  void setOutput(AVExtractorOutput* output) noexcept { output_ = output; }
  [[nodiscard]] AVExtractorOutput* getOutput() const noexcept { return output_; }
  void setTimestampAdjuster(std::shared_ptr<TimestampAdjuster> adjuster) {
    timestampAdjuster_ = std::move(adjuster);
  }
  [[nodiscard]] std::shared_ptr<TimestampAdjuster> getTimestampAdjuster() const override {
    return timestampAdjuster_;
  }

protected:
  int64_t clippedStartTimeUs_;
  int64_t clippedEndTimeUs_;
  std::shared_ptr<ChunkExtractor> chunkExtractor_;
  std::shared_ptr<TimestampAdjuster> timestampAdjuster_;
  AVExtractorOutput* output_ = nullptr;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_CHUNK_BASE_MEDIA_CHUNK_H
