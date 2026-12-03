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
#ifndef CORAL_PLAYBACK_SOURCE_CHUNK_SINGLE_SAMPLE_MEDIA_CHUNK_H
#define CORAL_PLAYBACK_SOURCE_CHUNK_SINGLE_SAMPLE_MEDIA_CHUNK_H

#include <coral/source/chunk/MediaChunk.h>

#include <coral/datasource/DataSource.h>

#include <atomic>
#include <vector>

namespace coral {

/**
 * A media chunk that contains exactly one sample.
 *
 * <p>Counterpart of ExoPlayer's
 * {@code androidx.media3.exoplayer.source.chunk.SingleSampleMediaChunk}. Useful for still images,
 * side-loaded subtitle samples and single-sample subtitle renditions.
 */
class SingleSampleMediaChunk final : public MediaChunk {
public:
  SingleSampleMediaChunk(std::string uri,
      int64_t rangeStart,
      int64_t rangeLength,
      std::shared_ptr<MediaFormat> trackFormat,
      int64_t startTimeUs,
      int64_t endTimeUs,
      int64_t chunkIndex,
      int64_t loadTaskId,
      AVDataSourceFactory dataSourceFactory) noexcept;

  ~SingleSampleMediaChunk() override = default;

  void load() override;
  void cancelLoad() override;
  [[nodiscard]] bool isLoadCompleted() const noexcept override { return loadCompleted_; }
  [[nodiscard]] bool isLoadCanceled() const noexcept { return loadCanceled_.load(); }
  [[nodiscard]] const std::vector<uint8_t>& getData() const noexcept { return data_; }

private:
  AVDataSourceFactory dataSourceFactory_;
  std::vector<uint8_t> data_;
  std::atomic<bool> loadCanceled_{ false };
  bool loadCompleted_ = false;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_CHUNK_SINGLE_SAMPLE_MEDIA_CHUNK_H
