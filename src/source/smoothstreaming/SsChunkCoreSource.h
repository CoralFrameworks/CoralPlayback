#ifndef CORAL_PLAYBACK_SOURCE_SMOOTHSTREAMING_SS_CHUNK_CORE_SOURCE_H
#define CORAL_PLAYBACK_SOURCE_SMOOTHSTREAMING_SS_CHUNK_CORE_SOURCE_H

#include <coral/source/chunk/BundledChunkExtractor.h>
#include <coral/source/chunk/ChunkSource.h>
#include <coral/source/hls/HlsPlaylist.h>

#include <coral/datasource/DataSource.h>

#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace coral {

/** A growing list of live fragment URIs, consumed by one long-lived data source. */
class SsLiveFragmentQueue final {
public:
  void append(const std::vector<std::string>& uris) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      uris_.insert(uris_.end(), uris.begin(), uris.end());
    }
    condition_.notify_all();
  }

  bool waitFor(size_t index, std::string& uri) {
    std::unique_lock<std::mutex> lock(mutex_);
    condition_.wait(lock, [this, index] { return stopped_ || index < uris_.size(); });
    if (index >= uris_.size()) {
      return false;
    }
    uri = uris_[index];
    return true;
  }

  void stop() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stopped_ = true;
    }
    condition_.notify_all();
  }

private:
  std::mutex mutex_;
  std::condition_variable condition_;
  std::vector<std::string> uris_;
  bool stopped_ = false;
};

/** One Smooth QualityLevel as a chunk-core representation. */
struct SsChunkCoreVariant final {
  std::vector<uint8_t> initializationData;
  std::vector<HlsSegment> fragments;
};

/**
 * SmoothStreaming fragments exposed through the shared chunk core.
 *
 * <p>The legacy Smooth period concatenated init + fragments itself. This source instead emits one
 * ContainerMediaChunk per fragment and prefixes the Smooth init segment, so the normal
 * ChunkSampleStream/ChunkMediaPeriod machinery owns loading, queueing and seeking.
 */
class SsChunkCoreSource final : public ChunkSource {
public:
  SsChunkCoreSource(std::vector<uint8_t> initializationData,
      std::vector<HlsSegment> fragments,
      AVDataSourceFactory dataSourceFactory);
  SsChunkCoreSource(std::vector<SsChunkCoreVariant> variants,
      AVDataSourceFactory dataSourceFactory,
      bool isLive = false);
  ~SsChunkCoreSource() override = default;
  [[nodiscard]] bool isLive() const override { return isLive_; }
  void setChunkAvailableCallback(std::function<void()> callback) override {
    chunkAvailableCallback_ = std::move(callback);
  }

  bool selectRepresentation(size_t index) override;
  bool selectRepresentation(size_t index, int64_t positionUs) override;
  [[nodiscard]] size_t getRepresentationCount() const { return chunksByVariant_.size(); }
  void appendFragments(size_t variantIndex, const std::vector<HlsSegment>& fragments);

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

  [[nodiscard]] size_t getChunkCount() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return activeVariant_ < chunksByVariant_.size() ? chunksByVariant_[activeVariant_].size() : 0;
  }

  [[nodiscard]] size_t getActiveRepresentationIndex() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return activeVariant_;
  }

private:
  void buildChunks();

  std::vector<SsChunkCoreVariant> variants_;
  std::vector<std::vector<std::shared_ptr<Chunk>>> chunksByVariant_;
  std::vector<std::vector<uint8_t>> initializations_;
  std::vector<std::shared_ptr<BundledChunkExtractor>> extractors_;
  std::vector<std::shared_ptr<SsLiveFragmentQueue>> liveQueues_;
  AVDataSourceFactory dataSourceFactory_;
  bool isLive_ = false;
  std::function<void()> chunkAvailableCallback_;
  mutable std::mutex mutex_;
  size_t activeVariant_ = 0;
  size_t nextIndex_ = 0;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_SMOOTHSTREAMING_SS_CHUNK_CORE_SOURCE_H
