#ifndef CORAL_PLAYBACK_DRM_WIN_WINDOWS_CONTENT_DECRYPTION_MODULE_H
#define CORAL_PLAYBACK_DRM_WIN_WINDOWS_CONTENT_DECRYPTION_MODULE_H

#if defined(_WIN32)

#include <coral/drm/DrmLicenseCallback.h>
#include <coral/drm/DrmSession.h>

#include <mfidl.h>
#include <mfcontentdecryptionmodule.h>

#include <memory>
#include <string>

namespace coral {

/** The CDM handles a protected decoder needs, without exposing raw keys. */
class WindowsCryptoConfig final : public NativeCryptoConfig {
public:
  IMFContentDecryptionModule* module = nullptr;
  IMFContentDecryptionModuleSession* session = nullptr;
  IMFTrustedInput* trustedInput = nullptr;

  [[nodiscard]] void* nativeModule() const override { return module; }
  [[nodiscard]] void* nativeSession() const override { return session; }
  [[nodiscard]] void* nativeTrustedInput() const override { return trustedInput; }
};

/**
 * A DrmSession backed by a Windows Content Decryption Module.
 *
 * <p>The factory is supplied by the application, because the CDM activation differs between a
 * packaged app, an EME host and a test harness. The session performs one synchronous
 * GenerateRequest/Update round through the DrmLicenseCallback and reports kLoaded once the CDM
 * reports a usable key. It does not expose raw key bytes: a protected decoder must read this session
 * instead.
 */
class WindowsDrmSession final : public DrmSession {
public:
  WindowsDrmSession(IMFContentDecryptionModuleFactory* factory, std::string keySystem,
      std::shared_ptr<DrmLicenseCallback> callback, const DrmInitData& initData);
  ~WindowsDrmSession() override;

  [[nodiscard]] State getState() const override { return state_; }
  [[nodiscard]] std::shared_ptr<CryptoInfo> getCryptoInfo() const override { return nullptr; }
  [[nodiscard]] std::shared_ptr<CryptoConfig> getCryptoConfig() const override {
    return cryptoConfig_;
  }
  [[nodiscard]] std::string getError() const override { return error_; }
  [[nodiscard]] bool playClearSamplesWithoutKeys() const override { return false; }
  [[nodiscard]] bool requiresSecureDecoder(const std::string& mimeType) const override {
    static_cast<void>(mimeType);
    return true;
  }
  bool renewLicense() override;

private:
  bool open();
  bool updateKeyStatus();

  std::string keySystem_;
  std::shared_ptr<DrmLicenseCallback> callback_;
  DrmInitData initData_;
  State state_ = State::kUninitialized;
  std::string error_;

  struct Impl;
  std::unique_ptr<Impl> impl_;
  std::shared_ptr<WindowsCryptoConfig> cryptoConfig_;
};

class WindowsDrmSessionManager final : public DrmSessionManager {
public:
  WindowsDrmSessionManager(IMFContentDecryptionModuleFactory* factory, std::string keySystem,
      std::shared_ptr<DrmLicenseCallback> callback);

  /** Creates the platform factory through IMFMediaEngineClassFactory4. */
  static std::shared_ptr<WindowsDrmSessionManager> create(std::string keySystem,
      std::shared_ptr<DrmLicenseCallback> callback);

  ~WindowsDrmSessionManager() override;

  std::shared_ptr<DrmSession> acquireSession(const DrmInitData& initData) override;
  void releaseSession(const std::shared_ptr<DrmSession>& session) override;

private:
  IMFContentDecryptionModuleFactory* factory_ = nullptr;
  std::string keySystem_;
  std::shared_ptr<DrmLicenseCallback> callback_;
};

} // namespace coral

#endif // _WIN32

#endif // CORAL_PLAYBACK_DRM_WIN_WINDOWS_CONTENT_DECRYPTION_MODULE_H