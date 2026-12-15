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
#ifndef CORAL_PLAYBACK_SOURCE_CHUNK_CONTAINER_MEDIA_CHUNK_H
#define CORAL_PLAYBACK_SOURCE_CHUNK_CONTAINER_MEDIA_CHUNK_H

#include <coral/source/chunk/BaseMediaChunk.h>

#include <coral/datasource/DataSource.h>

#include <atomic>
#include <limits>

namespace coral {

/**
 * A media chunk whose bytes are demuxed by a {@link ChunkExtractor}.
 *
 * <p>Counterpart of ExoPlayer's
 * {@code androidx.media3.exoplayer.source.chunk.ContainerMediaChunk}. The first implementation
 * buffers the bytes in the data source-backed extractor input; a later revision can expose a
 * bounded streaming input without changing the sample-stream contract.
 */
class ContainerMediaChunk final : public BaseMediaChunk {
public:
  ContainerMediaChunk(std::string uri,
      int64_t rangeStart,
      int64_t rangeLength,
      std::shared_ptr<MediaFormat> trackFormat,
      int64_t startTimeUs,
      int64_t endTimeUs,
      int64_t clippedStartTimeUs,
      int64_t clippedEndTimeUs,
      int64_t chunkIndex,
      int64_t loadTaskId,
      std::shared_ptr<ChunkExtractor> chunkExtractor,
      AVDataSourceFactory dataSourceFactory,
      int64_t sampleOffsetUs = std::numeric_limits<int64_t>::min()) noexcept;

  ~ContainerMediaChunk() override = default;

  void load() override;
  void cancelLoad() override;
  [[nodiscard]] bool isLoadCompleted() const noexcept override { return loadCompleted_; }
  [[nodiscard]] bool isLoadCanceled() const noexcept { return loadCanceled_.load(); }
  [[nodiscard]] int64_t getSampleOffsetUs() const override { return sampleOffsetUs_; }

private:
  AVDataSourceFactory dataSourceFactory_;
  int64_t sampleOffsetUs_ = std::numeric_limits<int64_t>::min();
  std::atomic<bool> loadCanceled_{ false };
  bool loadCompleted_ = false;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_CHUNK_CONTAINER_MEDIA_CHUNK_H
