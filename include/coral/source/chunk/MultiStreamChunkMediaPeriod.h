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
#ifndef CORAL_PLAYBACK_SOURCE_CHUNK_MULTI_STREAM_CHUNK_MEDIA_PERIOD_H
#define CORAL_PLAYBACK_SOURCE_CHUNK_MULTI_STREAM_CHUNK_MEDIA_PERIOD_H

#include <coral/source/chunk/ChunkMediaPeriod.h>
#include <coral/source/chunk/ChunkSource.h>
#include <coral/source/MediaPeriod.h>
#include <coral/selection/TrackGroup.h>

#include <memory>
#include <vector>

namespace coral {

class EventSampleStream;

/** One stream of a multi-stream chunk media period. */
struct ChunkMediaStream final {
  MediaType mediaType = MediaType::kMediaTypeVideo;
  std::shared_ptr<ChunkSource> chunkSource;
  std::shared_ptr<TrackGroup> trackGroup;
  std::shared_ptr<DrmSessionManager> drmSessionManager;
  DrmInitData drmInitData;
};

/** One non-chunk sample stream (for example DASH manifest events). */
struct EventMediaStream final {
  std::shared_ptr<TrackGroup> trackGroup;
  std::shared_ptr<EventSampleStream> stream;
};

/**
 * A MediaPeriod that owns several {@link ChunkMediaPeriod}s, one per track group.
 *
 * <p>This is the C++ shape of ExoPlayer's HLS/DASH/Smooth media period: one period, several track
 * groups and sample streams. Each child period owns one ChunkSampleStream and its own loader; the
 * parent aggregates track selection, buffering and loading while keeping the child's proven chunk
 * lifecycle.
 */
class MultiStreamChunkMediaPeriod final : public MediaPeriod,
                                          public std::enable_shared_from_this<MultiStreamChunkMediaPeriod> {
public:
  MultiStreamChunkMediaPeriod(std::vector<ChunkMediaStream> streams,
      std::shared_ptr<Allocator> allocator,
      std::vector<EventMediaStream> eventStreams = {});
  ~MultiStreamChunkMediaPeriod() override;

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

  [[nodiscard]] size_t getStreamCount() const { return children_.size(); }
  [[nodiscard]] const std::shared_ptr<ChunkMediaPeriod>& getChild(size_t index) const {
    return children_[index];
  }

private:
  class ChildCallback;

  void onChildPrepared(size_t index);
  void onChildContinueLoading();

  std::vector<std::shared_ptr<ChunkMediaPeriod>> children_;
  std::vector<EventMediaStream> eventStreams_;
  std::vector<std::shared_ptr<TrackGroup>> groups_;
  std::vector<std::shared_ptr<ChildCallback>> childCallbacks_;
  std::shared_ptr<Allocator> allocator_;
  std::shared_ptr<TrackGroupArray> trackGroups_;
  Callback* callback_ = nullptr;
  size_t preparedChildren_ = 0;
  bool prepared_ = false;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_CHUNK_MULTI_STREAM_CHUNK_MEDIA_PERIOD_H
