#ifndef CORAL_PLAYBACK_SOURCE_SMOOTHSTREAMING_MEDIA_SOURCE_FACTORY_H
#define CORAL_PLAYBACK_SOURCE_SMOOTHSTREAMING_MEDIA_SOURCE_FACTORY_H

#include <coral/drm/DrmSession.h>
#include <coral/drm/DrmSessionManagerProvider.h>
#include <coral/source/MediaSourceFactory.h>
#include <coral/datasource/DataSource.h>

#include <memory>

namespace coral {

class SmoothStreamingMediaSourceFactory final : public MediaSourceFactory {
public:
  explicit SmoothStreamingMediaSourceFactory(
      AVDataSourceFactory dataSourceFactory = nullptr,
      std::shared_ptr<DrmSessionManager> drmSessionManager = nullptr) noexcept;
  SmoothStreamingMediaSourceFactory(
      AVDataSourceFactory dataSourceFactory,
      std::shared_ptr<DrmSessionManager> drmSessionManager,
      std::shared_ptr<DrmSessionManagerProvider> drmSessionManagerProvider) noexcept;

  std::shared_ptr<MediaSource>
  createMediaSource(const std::shared_ptr<MediaItem>& mediaItem) override;

  /**
   * Materializes the first video quality of a SmoothStreaming VOD asset as a local fragmented MP4.
   *
   * <p>This exists as a bridge for protected playback: Media Foundation has no SmoothStreaming
   * source in the target Windows environment, while the Media Engine protected backend accepts a
   * local fragmented MP4 with a top-level pssh box. The method downloads at most
   * {@code maxFragments} fragments (0 means all) and writes {@code init + pssh + moof/mdat...}.
   */
  static bool exportLocalVideoMp4(const std::string& manifestUrl, const std::string& outputPath,
      size_t maxFragments = 3, AVDataSourceFactory dataSourceFactory = nullptr);

private:
  AVDataSourceFactory dataSourceFactory_;
  std::shared_ptr<DrmSessionManager> drmSessionManager_;
  std::shared_ptr<DrmSessionManagerProvider> drmSessionManagerProvider_;
};

} // namespace coral

#endif
