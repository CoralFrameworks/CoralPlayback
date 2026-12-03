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
#ifndef CORAL_PLAYBACK_SOURCE_DASH_DASH_CHUNK_SOURCE_H
#define CORAL_PLAYBACK_SOURCE_DASH_DASH_CHUNK_SOURCE_H

#include <coral/source/chunk/ChunkSource.h>
#include <coral/source/chunk/MediaChunkIterator.h>
#include <coral/source/dash/DashManifest.h>
#include <coral/source/dash/PlayerEmsgHandler.h>

#include <coral/datasource/DataSource.h>

#include <memory>
#include <utility>
#include <vector>

namespace coral {

class DashSegmentIndex;

/**
 * A ChunkSource over one or more DASH Representations.
 *
 * <p>Counterpart of ExoPlayer's {@code DashChunkSource}/{@code DefaultDashChunkSource}. A single
 * representation is the current clear VOD path; the vector constructor is the ABR seam: selecting
 * another representation resets the chunk cursor so the next chunk comes from the new
 * representation.
 */
class DashChunkSource final : public ChunkSource {
public:
  DashChunkSource(DashRepresentation representation,
      AVDataSourceFactory dataSourceFactory);
  DashChunkSource(std::vector<DashRepresentation> representations,
      AVDataSourceFactory dataSourceFactory);
  ~DashChunkSource() override = default;

  int64_t getAdjustedSeekPositionUs(int64_t positionUs) override;
  void maybeThrowError() override {}
  int getPreferredQueueSize(int64_t playbackPositionUs,
      const std::vector<std::shared_ptr<MediaChunk>>& queue) override;
  bool shouldCancelLoad(int64_t playbackPositionUs,
      const std::shared_ptr<Chunk>& loadingChunk,
      const std::vector<std::shared_ptr<MediaChunk>>& queue) override;
  void getNextChunk(const LoadingInfo& loadingInfo,
      int64_t loadPositionUs,
      const std::vector<std::shared_ptr<MediaChunk>>& queue,
      ChunkHolder& out) override;
  void onChunkLoadCompleted(const std::shared_ptr<Chunk>& chunk) override;
  bool onChunkLoadError(const std::shared_ptr<Chunk>& chunk,
      bool cancelable,
      const LoadErrorHandlingPolicy::LoadErrorInfo& loadErrorInfo,
      LoadErrorHandlingPolicy& loadErrorHandlingPolicy) override;
  void release() override;

  /** Switches to another representation; the next chunk comes from its first segment. */
  bool selectRepresentation(size_t index) override;
  bool selectRepresentation(size_t index, int64_t positionUs) override;

  /** Replaces the representation list after a live manifest refresh. */
  void updateRepresentations(std::vector<DashRepresentation> representations);

  /** Forwards in-band `emsg` boxes read from media chunks. */
  void setEmsgHandler(std::shared_ptr<PlayerEmsgHandler> handler) {
    emsgHandler_ = std::move(handler);
    buildChunks();
  }

  [[nodiscard]] size_t getRepresentationCount() const { return representations_.size(); }
  [[nodiscard]] size_t getActiveRepresentationIndex() const { return activeRepresentation_; }
  [[nodiscard]] size_t getChunkCount() const;
  /** Exposes the active representation's media chunk time ranges. */
  [[nodiscard]] std::unique_ptr<MediaChunkIterator> newChunkIterator() const;
  [[nodiscard]] const DashRepresentation& getRepresentation() const {
    return representations_[activeRepresentation_];
  }

private:
  void buildChunks();

  std::vector<DashRepresentation> representations_;
  std::vector<std::vector<std::shared_ptr<Chunk>>> chunksByRepresentation_;
  std::vector<std::shared_ptr<DashSegmentIndex>> segmentIndexes_;
  AVDataSourceFactory dataSourceFactory_;
  std::shared_ptr<PlayerEmsgHandler> emsgHandler_;
  size_t activeRepresentation_ = 0;
  size_t nextIndex_ = 0;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_DASH_DASH_CHUNK_SOURCE_H
