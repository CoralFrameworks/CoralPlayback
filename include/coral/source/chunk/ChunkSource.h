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
#ifndef CORAL_PLAYBACK_SOURCE_CHUNK_CHUNK_SOURCE_H
#define CORAL_PLAYBACK_SOURCE_CHUNK_CHUNK_SOURCE_H

#include <coral/source/chunk/ChunkHolder.h>
#include <coral/source/chunk/MediaChunk.h>
#include <coral/upstream/LoadErrorHandlingPolicy.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace coral {

/** The playback context passed to {@link ChunkSource::getNextChunk}. */
struct LoadingInfo final {
  int64_t playbackPositionUs = 0;
};

/**
 * A provider of chunks for a {@link ChunkSampleStream}.
 *
 * <p>Counterpart of ExoPlayer's
 * {@code androidx.media3.exoplayer.source.chunk.ChunkSource}. HLS/DASH/Smooth each provide one
 * implementation; the sample stream never knows a manifest or playlist.
 */
class ChunkSource {
public:
  virtual ~ChunkSource() = default;

  virtual int64_t getAdjustedSeekPositionUs(int64_t positionUs) = 0;

  virtual void maybeThrowError() = 0;

  virtual int getPreferredQueueSize(int64_t playbackPositionUs,
      const std::vector<std::shared_ptr<MediaChunk>>& queue) = 0;

  virtual bool shouldCancelLoad(int64_t playbackPositionUs,
      const std::shared_ptr<Chunk>& loadingChunk,
      const std::vector<std::shared_ptr<MediaChunk>>& queue) = 0;

  virtual void getNextChunk(const LoadingInfo& loadingInfo,
      int64_t loadPositionUs,
      const std::vector<std::shared_ptr<MediaChunk>>& queue,
      ChunkHolder& out) = 0;

  virtual void onChunkLoadCompleted(const std::shared_ptr<Chunk>& chunk) = 0;

  virtual bool onChunkLoadError(const std::shared_ptr<Chunk>& chunk,
      bool cancelable,
      const LoadErrorHandlingPolicy::LoadErrorInfo& loadErrorInfo,
      LoadErrorHandlingPolicy& loadErrorHandlingPolicy) = 0;

  virtual void release() = 0;

  /** Whether the source can receive more chunks after an end-of-stream observation. */
  [[nodiscard]] virtual bool isLive() const { return false; }

  /** Notifies the sample stream when a live source appends a chunk. */
  virtual void setChunkAvailableCallback(std::function<void()> callback) {
    static_cast<void>(callback);
  }

  /**
   * Selects an adaptive representation by index. Sources that expose one representation return
   * false; the default keeps existing sources compatible.
   */
  virtual bool selectRepresentation(size_t index) {
    static_cast<void>(index);
    return false;
  }

  /**
   * Selects a representation and positions its next chunk at {@code positionUs}. Sources that do
   * not support adaptive selection keep the index-only behavior.
   */
  virtual bool selectRepresentation(size_t index, int64_t positionUs) {
    static_cast<void>(positionUs);
    return selectRepresentation(index);
  }
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_CHUNK_CHUNK_SOURCE_H
