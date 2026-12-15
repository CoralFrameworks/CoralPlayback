#ifndef CORAL_PLAYBACK_DRM_WIN_WIN_HTTP_DRM_LICENSE_CALLBACK_H
#define CORAL_PLAYBACK_DRM_WIN_WIN_HTTP_DRM_LICENSE_CALLBACK_H

#if defined(_WIN32)

#include <coral/drm/DrmLicenseCallback.h>

#include <string>
#include <vector>

namespace coral {

/**
 * A synchronous DrmLicenseCallback backed by WinHTTP.
 *
 * <p>The request body is the CDM challenge. The response body is returned unchanged, which is what
 * a PlayReady or Widevine license response contains. The callback must be called off the playback
 * thread because it blocks on the network.
 */
class WinHttpDrmLicenseCallback final : public DrmLicenseCallback {
public:
  explicit WinHttpDrmLicenseCallback(std::string userAgent = "CoralPlayback",
      std::string contentType = "text/xml; charset=utf-8");

  std::vector<uint8_t> requestLicense(const std::string& keySystem,
      const std::vector<uint8_t>& challenge, const std::string& url) override;

  void setContentType(std::string contentType) { contentType_ = std::move(contentType); }
  void setDefaultUrl(std::string url) { defaultUrl_ = std::move(url); }
  void setTimeoutMs(int timeoutMs) { timeoutMs_ = timeoutMs; }

private:
  std::string userAgent_;
  std::string contentType_;
  std::string defaultUrl_;
  int timeoutMs_ = 15000;
};

} // namespace coral

#endif // _WIN32

#endif // CORAL_PLAYBACK_DRM_WIN_WIN_HTTP_DRM_LICENSE_CALLBACK_H