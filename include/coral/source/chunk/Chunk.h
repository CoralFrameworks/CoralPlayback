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
#ifndef CORAL_PLAYBACK_SOURCE_CHUNK_CHUNK_H
#define CORAL_PLAYBACK_SOURCE_CHUNK_CHUNK_H

#include <coral/upstream/LoadErrorHandlingPolicy.h>
#include <coral/upstream/Loader.h>

#include <coral/media/Format.h>

#include <cstdint>
#include <memory>
#include <string>

namespace coral {

/**
 * Base of a unit of work loaded by a ChunkSource and a ChunkSampleStream.
 *
 * <p>This is the C++ counterpart of ExoPlayer's
 * {@code androidx.media3.exoplayer.source.chunk.Chunk}. A chunk describes the bytes to load and the
 * media time range it belongs to. {@link DataChunk} implements the byte load; a future
 * {@code ContainerMediaChunk} runs a {@code ChunkExtractor} over those bytes.
 *
 * <p>Chunks are loaded on a {@code Loader} thread. Their metadata is immutable after construction;
 * only the load progress/error changes.
 */
class Chunk : public Loadable, public std::enable_shared_from_this<Chunk> {
public:
  Chunk(std::string uri,
      int64_t rangeStart,
      int64_t rangeLength,
      DataType type,
      std::shared_ptr<MediaFormat> trackFormat,
      int64_t startTimeUs,
      int64_t endTimeUs,
      int64_t loadTaskId) noexcept;

  ~Chunk() override = default;

  Chunk(const Chunk&) = delete;
  Chunk& operator=(const Chunk&) = delete;

  [[nodiscard]] const std::string& getUri() const noexcept { return uri_; }
  [[nodiscard]] int64_t getRangeStart() const noexcept { return rangeStart_; }
  [[nodiscard]] int64_t getRangeLength() const noexcept { return rangeLength_; }
  [[nodiscard]] DataType getType() const noexcept { return type_; }
  [[nodiscard]] const std::shared_ptr<MediaFormat>& getTrackFormat() const noexcept {
    return trackFormat_;
  }
  [[nodiscard]] int64_t getStartTimeUs() const noexcept { return startTimeUs_; }
  [[nodiscard]] int64_t getEndTimeUs() const noexcept { return endTimeUs_; }
  [[nodiscard]] int64_t getDurationUs() const noexcept { return endTimeUs_ - startTimeUs_; }
  [[nodiscard]] int64_t getLoadTaskId() const noexcept { return loadTaskId_; }

  /** Returns the bytes read by the last load attempt/view. */
  [[nodiscard]] int64_t getBytesLoaded() const noexcept { return bytesLoaded_; }

  /** Returns why the last load failed, or an empty string. */
  [[nodiscard]] std::string getLoadErrorMessage() const override { return loadErrorMessage_; }

protected:
  std::string uri_;
  int64_t rangeStart_;
  int64_t rangeLength_;
  DataType type_;
  std::shared_ptr<MediaFormat> trackFormat_;
  int64_t startTimeUs_;
  int64_t endTimeUs_;
  int64_t loadTaskId_;
  int64_t bytesLoaded_ = 0;
  std::string loadErrorMessage_;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_CHUNK_CHUNK_H
