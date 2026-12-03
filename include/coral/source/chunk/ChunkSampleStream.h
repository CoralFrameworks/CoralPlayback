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
#ifndef CORAL_PLAYBACK_SOURCE_CHUNK_CHUNK_SAMPLE_STREAM_H
#define CORAL_PLAYBACK_SOURCE_CHUNK_CHUNK_SAMPLE_STREAM_H

#include <coral/drm/DrmInitData.h>
#include <coral/drm/DrmSession.h>
#include <coral/source/SampleQueue.h>
#include <coral/source/SampleStream.h>
#include <coral/source/chunk/ChunkSource.h>
#include <coral/source/chunk/TimestampAdjuster.h>
#include <coral/upstream/Loader.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace coral {

/** The Loadable wrapper used by {@link ChunkSampleStream} to run a chunk on a Loader. */
class ChunkLoadable final : public Loadable {
public:
  explicit ChunkLoadable(std::shared_ptr<Chunk> chunk) : chunk_(std::move(chunk)) {}
  void cancelLoad() override { chunk_->cancelLoad(); }
  void load() override { chunk_->load(); }
  [[nodiscard]] std::string getLoadErrorMessage() const override {
    return chunk_->getLoadErrorMessage();
  }
  [[nodiscard]] const std::shared_ptr<Chunk>& getChunk() const { return chunk_; }

private:
  std::shared_ptr<Chunk> chunk_;
};

/**
 * A SampleStream fed by a ChunkSource.
 *
 * <p>Counterpart of ExoPlayer's
 * {@code androidx.media3.exoplayer.source.chunk.ChunkSampleStream}. This is the first C++ port:
 * it supports one selected track per stream (which is what a Coral renderer consumes), one
 * SampleQueue, the Loader lifecycle and chunk-boundary seeking. Multi-track output mapping is left
 * for the protocol migration, where the track groups are built from the real manifest.
 */
class ChunkSampleStream final : public SampleStream,
                                private LoaderCallback<class ChunkLoadable>,
                                private AVExtractorOutput,
                                private SampleQueue::UpstreamFormatChangedListener,
                                public std::enable_shared_from_this<ChunkSampleStream> {
public:
  ChunkSampleStream(MediaType mediaType,
      std::shared_ptr<ChunkSource> chunkSource,
      std::shared_ptr<Allocator> allocator,
      std::shared_ptr<LoadErrorHandlingPolicy> loadErrorHandlingPolicy,
      std::shared_ptr<Loader> loader = nullptr);
  ~ChunkSampleStream() override;

  ChunkSampleStream(const ChunkSampleStream&) = delete;
  ChunkSampleStream& operator=(const ChunkSampleStream&) = delete;

  [[nodiscard]] MediaType getMediaType() const override { return mediaType_; }
  [[nodiscard]] bool isReady() const override;
  ReadDataResult readData(FormatHolder& formatHolder,
      AVPacketBuffer* packetBuffer,
      bool formatRequired) override;
  int skipData(int64_t positionUs) override;

  void discardBuffer(int64_t positionUs, bool toKeyframe);
  int64_t getNextLoadPositionUs() const;
  bool continueLoading(int64_t positionUs);
  bool isLoading() const;
  int64_t seekToUs(int64_t positionUs);
  void release();

  [[nodiscard]] const std::shared_ptr<SampleQueue>& getSampleQueue() const {
    return selectedQueue();
  }
  [[nodiscard]] const std::vector<std::shared_ptr<SampleQueue>>& getSampleQueues() const {
    return queues_;
  }
  [[nodiscard]] const std::vector<int>& getTrackIds() const { return trackIds_; }
  [[nodiscard]] size_t getSelectedQueueIndex() const { return selectedQueueIndex_; }
  bool selectTrack(int trackId);
  void setDrm(std::shared_ptr<DrmSessionManager> manager, DrmInitData initData);
  void setTimestampAdjuster(std::shared_ptr<TimestampAdjuster> adjuster);
  void setFormatKnownCallback(std::function<void()> callback) {
    formatKnownCallback_ = std::move(callback);
  }
  void setProgressCallback(std::function<void()> callback) {
    progressCallback_ = std::move(callback);
  }
  [[nodiscard]] bool isLoadingFinished() const { return loadingFinished_; }
  [[nodiscard]] size_t getMediaChunkCount() const { return mediaChunks_.size(); }

private:
  void onLoadCompleted(ChunkLoadable* loadable, int64_t startTimeMs,
      int64_t loadDurationMs) override;
  void onLoadCanceled(ChunkLoadable* loadable, int64_t startTimeMs,
      int64_t loadDurationMs, bool released) override;
  LoadErrorAction onLoadError(ChunkLoadable* loadable, const std::string& errorMessage,
      int errorCount, int64_t startTimeMs, int64_t loadDurationMs) override;
  void onUpstreamFormatChanged(const std::shared_ptr<MediaFormat>& format) override;

  std::shared_ptr<AVTrackOutput> track(int id, MediaType type,
      AVTrackOutput::SampleConsumer consumer) override;
  std::shared_ptr<AVTrackOutput> track(int id,
      AVTrackOutput::SampleConsumer consumer) override;
  void seekMap(std::shared_ptr<AVSeekMap> seekMap) override;

  MediaType mediaType_;
  std::shared_ptr<ChunkSource> chunkSource_;
  std::shared_ptr<Allocator> allocator_;
  std::shared_ptr<LoadErrorHandlingPolicy> loadErrorHandlingPolicy_;
  class OffsettingConsumer;
  std::vector<std::shared_ptr<OffsettingConsumer>> sampleConsumers_;
  std::shared_ptr<Loader> loader_;
  std::shared_ptr<DrmSessionManager> drmSessionManager_;
  DrmInitData drmInitData_;
  std::shared_ptr<TimestampAdjuster> timestampAdjuster_;
  int64_t currentSampleOffsetUs_ = INT64_MIN;
  [[nodiscard]] const std::shared_ptr<SampleQueue>& selectedQueue() const;

  std::vector<std::shared_ptr<SampleQueue>> queues_;
  std::vector<int> trackIds_;
  std::vector<MediaType> queueTypes_;
  std::vector<std::shared_ptr<AVTrackOutput>> trackOutputs_;
  size_t selectedQueueIndex_ = 0;
  std::vector<std::shared_ptr<MediaChunk>> mediaChunks_;
  std::shared_ptr<ChunkLoadable> loadingLoadable_;
  std::function<void()> formatKnownCallback_;
  std::function<void()> progressCallback_;
  int64_t lastLoadedEndUs_ = 0;
  int64_t lastSeekPositionUs_ = 0;
  bool loadingFinished_ = false;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_CHUNK_CHUNK_SAMPLE_STREAM_H
