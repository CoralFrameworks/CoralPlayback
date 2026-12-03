#ifndef CORAL_PLAYBACK_SOURCE_HLS_PLAYLIST_TRACKER_H
#define CORAL_PLAYBACK_SOURCE_HLS_PLAYLIST_TRACKER_H

#include <coral/source/hls/HlsPlaylist.h>

#include <coral/datasource/DataSource.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace coral {

/**
 * Loads an HLS playlist with a primary URL and optional redundant URLs.
 *
 * <p>Counterpart of ExoPlayer's {@code HlsPlaylistTracker}: it keeps the last successfully loaded
 * playlist so a transient failure can fall back to a stale playlist instead of stopping playback.
 * It also performs LL-HLS blocking reloads with _HLS_msn and _HLS_part.
 */
class HlsPlaylistTracker final {
public:
  HlsPlaylistTracker(std::string url, AVDataSourceFactory dataSourceFactory);
  HlsPlaylistTracker(std::string primaryUrl,
      std::vector<std::string> redundantUrls,
      AVDataSourceFactory dataSourceFactory);

  [[nodiscard]] HlsPlaylist load() const;

  [[nodiscard]] HlsPlaylist loadBlocking(int64_t mediaSequence, int64_t partIndex,
      int timeoutMs, bool skip = false, const std::string& skipValue = "YES") const;

  [[nodiscard]] static std::string buildBlockingUrl(const std::string& url,
      int64_t mediaSequence, int64_t partIndex, bool skip = false,
      const std::string& skipValue = "YES");

  [[nodiscard]] bool hasPlaylist() const;
  [[nodiscard]] bool isStale() const;
  [[nodiscard]] HlsPlaylist getLastPlaylist() const;
  [[nodiscard]] const std::string& getActiveUrl() const;

private:
  [[nodiscard]] HlsPlaylist loadFrom(const std::string& url) const;
  void remember(const HlsPlaylist& playlist, bool fromRedundant) const;

  std::string url_;
  std::vector<std::string> redundantUrls_;
  AVDataSourceFactory dataSourceFactory_;
  mutable HlsPlaylist lastPlaylist_;
  mutable bool hasPlaylist_ = false;
  mutable bool usingRedundant_ = false;
  mutable std::string activeUrl_;
  mutable std::chrono::steady_clock::time_point lastLoadTime_;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_HLS_PLAYLIST_TRACKER_H
