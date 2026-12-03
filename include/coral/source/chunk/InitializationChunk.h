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
#ifndef CORAL_PLAYBACK_SOURCE_CHUNK_INITIALIZATION_CHUNK_H
#define CORAL_PLAYBACK_SOURCE_CHUNK_INITIALIZATION_CHUNK_H

#include <coral/source/chunk/BaseMediaChunk.h>

#include <coral/datasource/DataSource.h>

#include <atomic>

namespace coral {

/**
 * A chunk that only initializes the extractor, without producing media samples.
 *
 * <p>Counterpart of ExoPlayer's
 * {@code androidx.media3.exoplayer.source.chunk.InitializationChunk}. HLS/DASH use it for an
 * initialization segment that is loaded separately from the media chunks.
 */
class InitializationChunk final : public BaseMediaChunk {
public:
  InitializationChunk(std::string uri,
      int64_t rangeStart,
      int64_t rangeLength,
      std::shared_ptr<MediaFormat> trackFormat,
      int64_t loadTaskId,
      std::shared_ptr<ChunkExtractor> chunkExtractor,
      AVDataSourceFactory dataSourceFactory) noexcept;

  ~InitializationChunk() override = default;

  void load() override;
  void cancelLoad() override;
  [[nodiscard]] bool isLoadCompleted() const noexcept override { return loadCompleted_; }
  [[nodiscard]] bool isLoadCanceled() const noexcept { return loadCanceled_.load(); }

private:
  AVDataSourceFactory dataSourceFactory_;
  std::atomic<bool> loadCanceled_{ false };
  bool loadCompleted_ = false;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_CHUNK_INITIALIZATION_CHUNK_H
