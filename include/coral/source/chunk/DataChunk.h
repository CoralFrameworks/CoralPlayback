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
#ifndef CORAL_PLAYBACK_SOURCE_CHUNK_DATA_CHUNK_H
#define CORAL_PLAYBACK_SOURCE_CHUNK_DATA_CHUNK_H

#include <coral/source/chunk/Chunk.h>

#include <coral/datasource/DataSource.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace coral {

/**
 * A chunk that loads a byte range into memory.
 *
 * <p>This is the first stage of the ExoPlayer chunk port. It intentionally exposes the loaded
 * bytes so that a ContainerMediaChunk can feed them to a {@code ChunkExtractor}; the final design
 * will stream the bytes through an extractor input instead of buffering the whole chunk. Keeping
 * the byte buffer here makes the load/retry/cancel semantics testable before the extraction layer
 * is migrated.
 */
class DataChunk : public Chunk {
public:
  DataChunk(std::string uri,
      int64_t rangeStart,
      int64_t rangeLength,
      DataType type,
      std::shared_ptr<MediaFormat> trackFormat,
      int64_t startTimeUs,
      int64_t endTimeUs,
      int64_t loadTaskId,
      AVDataSourceFactory dataSourceFactory) noexcept;

  ~DataChunk() override = default;

  DataChunk(const DataChunk&) = delete;
  DataChunk& operator=(const DataChunk&) = delete;

  void load() override;
  void cancelLoad() override;

  [[nodiscard]] bool isLoadCompleted() const noexcept { return loadCompleted_; }
  [[nodiscard]] bool isLoadCanceled() const noexcept { return loadCanceled_.load(); }
  [[nodiscard]] const std::vector<uint8_t>& getData() const noexcept { return data_; }

private:
  AVDataSourceFactory dataSourceFactory_;
  std::vector<uint8_t> data_;
  std::atomic<bool> loadCanceled_{ false };
  bool loadCompleted_ = false;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_CHUNK_DATA_CHUNK_H
