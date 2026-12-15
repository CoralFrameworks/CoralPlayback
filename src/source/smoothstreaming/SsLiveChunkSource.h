#ifndef CORAL_PLAYBACK_SOURCE_SMOOTHSTREAMING_SS_LIVE_CHUNK_SOURCE_H
#define CORAL_PLAYBACK_SOURCE_SMOOTHSTREAMING_SS_LIVE_CHUNK_SOURCE_H

#include <coral/source/chunk/BundledChunkExtractor.h>
#include <coral/source/chunk/ChunkSource.h>
#include <coral/source/hls/HlsPlaylist.h>

#include "SsChunkCoreSource.h"

#include <coral/datasource/DataSource.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace coral {

/** One Smooth live QualityLevel. */
struct SsLiveVariant final {
  std::vector<uint8_t> initializationData;
  std::vector<HlsSegment> fragments;
};

/**
 * SmoothStreaming live fragments exposed as an Exo-style live ChunkSource.
 *
 * <p>This source owns only the live path: one long-lived media chunk per quality, a fragment queue
 * that grows as the manifest refreshes, and no VOD fragment materialization.
 */
class SsLiveChunkSource final : public ChunkSource {
public:
  SsLiveChunkSource(std::vector<SsLiveVariant> variants, AVDataSourceFactory dataSourceFactory);
  ~SsLiveChunkSource() override;

  [[nodiscard]] bool isLive() const override { return true; }
  void setChunkAvailableCallback(std::function<void()> callback) override {
    chunkAvailableCallback_ = std::move(callback);
  }
  bool selectRepresentation(size_t index) override;
  bool selectRepresentation(size_t index, int64_t positionUs) override;
  [[nodiscard]] size_t getRepresentationCount() const { return chunks_.size(); }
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

private:
  void buildChunks();
  std::vector<std::shared_ptr<Chunk>> chunks_;
  std::vector<SsLiveVariant> variants_;
  std::vector<std::shared_ptr<SsLiveFragmentQueue>> queues_;
  AVDataSourceFactory dataSourceFactory_;
  std::function<void()> chunkAvailableCallback_;
  mutable std::mutex mutex_;
  size_t activeVariant_ = 0;
  size_t nextIndex_ = 0;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_SMOOTHSTREAMING_SS_LIVE_CHUNK_SOURCE_H
