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
#ifndef CORAL_PLAYBACK_SOURCE_CHUNK_CHUNK_MEDIA_PERIOD_H
#define CORAL_PLAYBACK_SOURCE_CHUNK_CHUNK_MEDIA_PERIOD_H

#include <coral/source/chunk/ChunkSampleStream.h>
#include <coral/source/MediaPeriod.h>
#include <coral/selection/TrackGroup.h>

#include <memory>
#include <vector>

namespace coral {

/**
 * A one-stream MediaPeriod over an explicit chunk list.
 *
 * <p>This is the first bridge between the ExoPlayer-shaped chunk layer and Coral's MediaPeriod
 * contract. It is intentionally single-track: HLS/DASH will build one period per selected track
 * (or extend this class to multiple streams) when they migrate onto the chunk core.
 */
class ChunkMediaPeriod final : public MediaPeriod,
                               public std::enable_shared_from_this<ChunkMediaPeriod> {
public:
  ChunkMediaPeriod(std::vector<std::shared_ptr<Chunk>> chunks,
      MediaType mediaType,
      std::shared_ptr<Allocator> allocator);
  ChunkMediaPeriod(std::shared_ptr<ChunkSource> chunkSource,
      MediaType mediaType,
      std::shared_ptr<Allocator> allocator,
      std::shared_ptr<TrackGroup> fixedTrackGroup = nullptr,
      std::shared_ptr<DrmSessionManager> drmSessionManager = nullptr,
      DrmInitData drmInitData = {});
  ~ChunkMediaPeriod() override;

  void prepare(Callback* callback, int64_t positionUs) override;
  void release() override;
  void maybeThrowPrepareError() override {}
  [[nodiscard]] const std::shared_ptr<TrackGroupArray>& getTrackGroups() const override;
  int64_t selectTracks(const std::vector<std::shared_ptr<TrackSelection>>& selections,
      const std::vector<bool>& mayRetainStreamFlags,
      std::vector<std::shared_ptr<SampleStream>>& streams,
      std::vector<bool>& streamResetFlags,
      int64_t positionUs) override;
  void discardBuffer(int64_t positionUs, bool toKeyframe) override;
  int64_t readDiscontinuity() override;
  int64_t seekToUs(int64_t positionUs) override;
  int64_t getAdjustedSeekPositionUs(
      int64_t positionUs, const SeekParameters& seekParameters) override;
  int64_t getBufferedPositionUs() override;
  int64_t getNextLoadPositionUs() override;
  bool continueLoading(int64_t positionUs) override;
  bool isLoading() override;
  void reevaluateBuffer(int64_t positionUs) override;

  [[nodiscard]] const std::shared_ptr<ChunkSampleStream>& getStream() const { return stream_; }

private:
  class VectorChunkSource;

  void onFormatKnown();

  std::vector<std::shared_ptr<Chunk>> chunks_;
  MediaType mediaType_;
  std::shared_ptr<Allocator> allocator_;
  std::shared_ptr<ChunkSource> chunkSource_;
  std::shared_ptr<ChunkSampleStream> stream_;
  std::shared_ptr<TrackGroupArray> trackGroups_;
  std::shared_ptr<TrackGroup> fixedTrackGroup_;
  std::shared_ptr<DrmSessionManager> drmSessionManager_;
  DrmInitData drmInitData_;
  Callback* callback_ = nullptr;
  bool prepared_ = false;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_CHUNK_CHUNK_MEDIA_PERIOD_H
