#ifndef CORAL_PLAYBACK_SOURCE_STREAMING_URL_H
#define CORAL_PLAYBACK_SOURCE_STREAMING_URL_H

#include <string>

namespace coral {

/** The container/streaming protocol implied by a media URL. */
enum class StreamingUrlType {
  kProgressive,
  kHls,
  kDash,
  kSmoothStreaming,
};

/**
 * Classifies a URL without fetching it.
 *
 * <p>Besides the usual file suffixes this recognizes the query/path form used by Azure Media
 * Services dynamic packaging:
 *
 * <pre>
 * .../asset.ism/manifest
 * .../asset.ism/manifest(format=m3u8-aapl)
 * .../asset.ism/manifest(format=mpd-time-csf)
 * </pre>
 *
 * The suffix matching is case insensitive because the Smooth manifest is spelled both
 * {@code Manifest} and {@code manifest}.
 */
[[nodiscard]] StreamingUrlType classifyStreamingUrl(const std::string& url);

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_STREAMING_URL_H
