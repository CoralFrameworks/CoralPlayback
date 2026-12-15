#ifndef CORAL_PLAYBACK_DRM_DRM_SESSION_H
#define CORAL_PLAYBACK_DRM_DRM_SESSION_H

#include <coral/codec/CryptoConfig.h>
#include <coral/media/CryptoInfo.h>

#include "DrmInitData.h"

#include <memory>
#include <string>

namespace coral {

/** A DRM session, the playback counterpart of ExoPlayer's DrmSession. */
class DrmSession {
public:
  enum class State {
    kUninitialized,
    kLoading,
    kLoaded,
    kError,
    kReleased,
  };

  virtual ~DrmSession() = default;

  [[nodiscard]] virtual State getState() const = 0;

  /** The decoder configuration for this session, or null while no key is loaded. */
  [[nodiscard]] virtual std::shared_ptr<CryptoConfig> getCryptoConfig() const { return nullptr; }

  /** The CryptoInfo a codec uses for the next sample, or null while no key is loaded. */
  [[nodiscard]] virtual std::shared_ptr<CryptoInfo> getCryptoInfo() const = 0;

  /** The reason the session is in the error state, or an empty string. */
  [[nodiscard]] virtual std::string getError() const { return {}; }

  /** Attempts to renew an expired license, returning true when keys are available again. */
  virtual bool renewLicense() { return false; }

  /** Whether playback of this mime type must use a platform-protected decoder. */
  [[nodiscard]] virtual bool requiresSecureDecoder(const std::string& mimeType) const {
    static_cast<void>(mimeType);
    return false;
  }

  /** Whether clear samples may be read before keys are available. */
  [[nodiscard]] virtual bool playClearSamplesWithoutKeys() const { return false; }
};

/**
 * Acquires and releases DrmSessions for the schemes of a DrmInitData.
 *
 * <p>This is the playback seam ExoPlayer calls DrmSessionManager. CoralMedia currently has no DRM
 * module, so the default implementation is a no-op; a platform DRM manager can be supplied without
 * changing the HLS/DASH source flow.
 */
class DrmSessionReference {
public:
  virtual ~DrmSessionReference() = default;
  virtual void release() {}
};

class DrmSessionManager {
public:
  virtual ~DrmSessionManager() = default;

  virtual std::shared_ptr<DrmSession> acquireSession(const DrmInitData& initData) = 0;

  virtual void releaseSession(const std::shared_ptr<DrmSession>& session) = 0;

  /** Keeps the resources of the session for a queued format alive until released. */
  virtual std::shared_ptr<DrmSessionReference> preacquireSession(const DrmInitData& initData) {
    static_cast<void>(initData);
    return nullptr;
  }

  /** Returns the 16-byte key for a sample KID, or an empty vector when unknown. */
  virtual std::vector<uint8_t> getKeyForKID(const std::vector<uint8_t>& keyId) {
    static_cast<void>(keyId);
    return {};
  }
};

/** A DrmSessionManager that leaves every sample unencrypted. */
class NoDrmSessionManager final : public DrmSessionManager {
public:
  std::shared_ptr<DrmSession> acquireSession(const DrmInitData& initData) override {
    static_cast<void>(initData);
    return nullptr;
  }

  void releaseSession(const std::shared_ptr<DrmSession>& session) override {
    static_cast<void>(session);
  }
};

} // namespace coral

#endif // CORAL_PLAYBACK_DRM_DRM_SESSION_H
