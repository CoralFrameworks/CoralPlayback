#ifndef CORAL_PLAYBACK_DRM_DRM_LICENSE_CALLBACK_H
#define CORAL_PLAYBACK_DRM_DRM_LICENSE_CALLBACK_H

#include <cstdint>
#include <string>
#include <vector>

namespace coral {

/**
 * Sends a platform DRM challenge to a license server and returns its response.
 *
 * <p>This is the playback counterpart of ExoPlayer's MediaDrmCallback. A platform session calls it
 * synchronously; a production callback should perform the HTTP request off the playback thread.
 */
class DrmLicenseCallback {
public:
  virtual ~DrmLicenseCallback() = default;

  virtual std::vector<uint8_t> requestLicense(const std::string& keySystem,
      const std::vector<uint8_t>& challenge, const std::string& url) = 0;
};

} // namespace coral

#endif // CORAL_PLAYBACK_DRM_DRM_LICENSE_CALLBACK_H