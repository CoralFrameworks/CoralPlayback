#ifndef CORAL_PLAYBACK_SOURCE_HLS_SAMPLE_STREAM_WRAPPER_H
#define CORAL_PLAYBACK_SOURCE_HLS_SAMPLE_STREAM_WRAPPER_H

#include <coral/drm/DrmInitData.h>
#include <coral/drm/DrmSession.h>

#include <coral/source/MediaPeriod.h>
#include <coral/source/SampleQueue.h>

#include "HlsChunkSource.h"

#include <coral/datasource/DataSource.h>
#include <coral/upstream/Loader.h>
#include <coral/upstream/SlidingPercentile.h>

#include <coral/extractor/Extractor.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace coral {

class HlsPlaylistTracker;

/** One selectable variant: its segment sequence and its initialization segment. */
struct SegmentVariant final {
  std::vector<HlsSegment> segments;
  std::string initializationUri;
  int bandwidth = 0;
  DrmInitData drmInitData;
  MediaType mediaType = MediaType::kMediaTypeInvalid;
  int width = 0;
  int height = 0;
  std::string codecs;
  int64_t initializationRangeStart = -1;
  int64_t initializationRangeLength = -1;
  bool live = false;
  int64_t targetDurationUs = 0;
  std::string playlistUrl;
  std::string pathwayId;
  std::vector<std::string> redundantPlaylistUrls;
  std::string language;
  HlsPreloadHint preloadHint;
  std::vector<uint8_t> initializationData;
};

/**
 * The C++ counterpart of ExoPlayer's HlsSampleStreamWrapper.
 *
 * <p>One wrapper owns the SampleQueues, the track groups and the active HlsChunkSource. A
 * multivariant playlist creates one chunk source per variant; selectTracks changes the active
 * variant at a chunk boundary while the queues, and therefore the timeline, stay alive.
 */
class HlsSampleStreamWrapper final : public MediaPeriod,
                                     public AVExtractorOutput,
                                     public SampleQueue::UpstreamFormatChangedListener,
                                     public std::enable_shared_from_this<HlsSampleStreamWrapper> {
public:
  class SampleAesTsDecryptor;
  HlsSampleStreamWrapper(std::vector<SegmentVariant> variants,
      std::shared_ptr<Allocator> allocator,
      AVDataSourceFactory dataSourceFactory,
      std::shared_ptr<DrmSessionManager> drmSessionManager = nullptr);

  HlsSampleStreamWrapper(std::vector<HlsSegment> segments,
      std::string initializationUri,
      std::shared_ptr<Allocator> allocator,
      AVDataSourceFactory dataSourceFactory,
      std::shared_ptr<DrmSessionManager> drmSessionManager = nullptr);

  ~HlsSampleStreamWrapper() override;

  void prepare(Callback* callback, int64_t positionUs) override;
  void maybeThrowPrepareError() override;
  [[nodiscard]] const std::shared_ptr<TrackGroupArray>& getTrackGroups() const override;
  int64_t selectTracks(const std::vector<std::shared_ptr<TrackSelection>>& selections,
      const std::vector<bool>& mayRetainStreamFlags,
      std::vector<std::shared_ptr<SampleStream>>& streams,
      std::vector<bool>& streamResetFlags,
      int64_t positionUs) override;
  void discardBuffer(int64_t positionUs, bool toKeyframe) override;
  int64_t readDiscontinuity() override;
  int64_t seekToUs(int64_t positionUs) override;
  int64_t getAdjustedSeekPositionUs(int64_t positionUs,
      const SeekParameters& seekParameters) override;
  int64_t getBufferedPositionUs() override;
  int64_t getNextLoadPositionUs() override;
  bool continueLoading(int64_t positionUs) override;
  bool isLoading() override;
  void reevaluateBuffer(int64_t positionUs) override;
  void release() override;

  std::shared_ptr<AVTrackOutput>
  track(int id, MediaType type, AVTrackOutput::SampleConsumer consumer) override;
  std::shared_ptr<AVTrackOutput>
  track(int id, AVTrackOutput::SampleConsumer consumer) override;
  void seekMap(std::shared_ptr<AVSeekMap> seekMap) override;
  void endTracks() override;
  void onUpstreamFormatChanged(const std::shared_ptr<MediaFormat>& format) override;

  /** Appends segments discovered by a live manifest refresh to one variant. */
  bool appendSegments(size_t variantIndex, const std::vector<HlsSegment>& segments);

  void setTimelineOffsetUs(int64_t offsetUs) { timelineOffsetUs_ = offsetUs; }
  void setTimelineChangedCallback(std::function<void(int64_t)> callback) {
    timelineChanged_ = std::move(callback);
  }

  [[nodiscard]] const DrmInitData& getDrmInitData() const { return drmInitData_; }
  [[nodiscard]] const std::shared_ptr<DrmSession>& getDrmSession() const { return drmSession_; }

private:
  class HlsSampleStream;
  class ChunkLoadable;
  class ChunkLoaderCallback;

  [[nodiscard]] HlsChunkSource& chunkSource() { return *chunkSources_[activeVariant_]; }
  [[nodiscard]] SegmentVariant& activeVariant() {
    return variants_[static_cast<size_t>(activeVariant_)];
  }

  [[nodiscard]] const SegmentVariant& activeVariant() const {
    return variants_[activeVariant_];
  }
  bool loadChunk(const HlsChunk& chunk);
  int64_t probeFirstTimestamp(const std::string& uri, const HlsKey& key,
      int64_t sequence, int64_t rangeStart = -1, int64_t rangeLength = -1);

  /** Reloads a live media playlist and appends only the new segments. */
  bool refreshLivePlaylist();
  void finishPrepare();
  void buildTrackGroups();
  void switchVariant(size_t index, int64_t positionUs);
  void updateActiveVariantDrm();
  void maybeAdaptVariant();

  std::vector<SegmentVariant> variants_;
  DrmInitData drmInitData_;
  DrmInitData currentChunkDrmInitData_;
  std::shared_ptr<DrmSessionManager> drmSessionManager_;
  std::shared_ptr<DrmSession> drmSession_;
  std::vector<std::unique_ptr<HlsChunkSource>> chunkSources_;
  size_t activeVariant_ = 0;
  int pendingVariant_ = -1;
  std::shared_ptr<Allocator> allocator_;
  AVDataSourceFactory dataSourceFactory_;
  Callback* callback_ = nullptr;
  std::function<void(int64_t)> timelineChanged_;

  std::vector<std::shared_ptr<SampleQueue>> queues_;
  std::vector<MediaType> queueTypes_;
  /** The queue index behind each entry of {@link trackGroups_}. */
  std::vector<size_t> trackGroupQueueIndices_;
  std::map<int, size_t> trackQueueIndices_;
  std::vector<std::shared_ptr<AVTrackOutput>> outputs_;
  std::shared_ptr<TrackGroupArray> trackGroups_;
  std::vector<std::shared_ptr<TrackSelection>> selections_;
  std::vector<std::shared_ptr<HlsSampleStream>> streams_;
  std::mutex preloadMutex_;
  std::map<std::string, std::vector<uint8_t>> preloadedParts_;

  bool prepared_ = false;
  bool loadingFinished_ = false;
  bool released_ = false;
  std::string prepareError_;
  int64_t durationUs_ = 0;
  int64_t lastLoadedEndUs_ = 0;
  int64_t timestampOffsetUs_ = 0;
  int64_t timelineOffsetUs_ = 0;
  int64_t currentPositionUs_ = 0;
  int64_t pendingDiscontinuityUs_ = Definitions::kTimeUnset;
  int64_t chunkSampleOffsetUs_ = 0;
  int64_t lastChunkBytes_ = 0;
  int64_t lastLoadDurationUs_ = 0;
  int64_t lastLiveRefreshMs_ = 0;
  int64_t lastLoadedSequence_ = -1;
  int64_t lastLoadedPartIndex_ = -1;
  bool lastCanBlockReload_ = false;
  int64_t lastPartHoldBackUs_ = 0;
  SlidingPercentile bandwidthPercentile_{2000};
  std::mutex bandwidthMutex_;

  std::unique_ptr<HlsPlaylistTracker> liveTracker_;
  std::string liveTrackerUrl_;
  std::shared_ptr<SampleAesTsDecryptor> sampleAesDecryptor_;
  class PlaylistLoadable;
  class PlaylistLoaderCallback;
  bool startLivePlaylistLoad(int64_t delayMs = 0);
  void prefetchPreloadHint(const HlsPreloadHint& hint);
  void onLivePlaylistLoaded(HlsPlaylist playlist);
  void refreshInactiveVariants();
  void onInactiveVariantsLoaded(std::vector<std::pair<size_t, HlsPlaylist>> playlists);
  std::shared_ptr<EventLooper> looper_;
  std::unique_ptr<Loader> playlistLoader_;
  std::unique_ptr<PlaylistLoaderCallback> playlistLoaderCallback_;
  bool livePlaylistLoading_ = false;
  class VariantLoadable;
  class VariantLoaderCallback;
  std::unique_ptr<Loader> variantLoader_;
  std::unique_ptr<VariantLoaderCallback> variantLoaderCallback_;
  bool variantLoading_ = false;
  std::unique_ptr<Loader> loader_;
  std::unique_ptr<ChunkLoaderCallback> loaderCallback_;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_HLS_SAMPLE_STREAM_WRAPPER_H
