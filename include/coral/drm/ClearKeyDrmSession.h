#ifndef CORAL_PLAYBACK_DRM_CLEAR_KEY_DRM_SESSION_H
#define CORAL_PLAYBACK_DRM_CLEAR_KEY_DRM_SESSION_H

#include <coral/media/CryptoInfo.h>

#include "DrmSession.h"

#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace coral {

/** A no-op DrmSession that exposes a ClearKey CryptoInfo. */
class ClearKeyDrmSession final : public DrmSession {
public:
  explicit ClearKeyDrmSession(std::shared_ptr<CryptoInfo> cryptoInfo,
      State state = State::kLoaded, std::string error = {})
      : cryptoInfo(std::move(cryptoInfo)), state(state), error(std::move(error)) {
  }

  [[nodiscard]] State getState() const override { return state; }
  [[nodiscard]] std::string getError() const override { return error; }

  [[nodiscard]] std::shared_ptr<CryptoInfo> getCryptoInfo() const override {
    return cryptoInfo;
  }

private:
  std::shared_ptr<CryptoInfo> cryptoInfo;
  State state;
  std::string error;
};

/**
 * A minimal ClearKey manager.
 *
 * <p>The keys are supplied by the application, keyed by the KID hex string from the MPD/HLS
 * initialization data. A platform DRM manager replaces this class later; the HLS/DASH source flow
 * and the sample CryptoInfo path stay the same.
 */
class ClearKeyDrmSessionReference final : public DrmSessionReference {
public:
  explicit ClearKeyDrmSessionReference(std::shared_ptr<DrmSession> session)
      : session(std::move(session)) {}

  void release() override { session.reset(); }

private:
  std::shared_ptr<DrmSession> session;
};

class ClearKeyDrmSessionManager final : public DrmSessionManager {
public:
  explicit ClearKeyDrmSessionManager(std::map<std::string, std::vector<uint8_t>> keys)
      : keys(std::move(keys)) {
  }

  std::shared_ptr<DrmSession> acquireSession(const DrmInitData& initData) override {
    for (const auto& scheme : initData.getSchemeData()) {
      const std::string keyId = toHex(scheme.keyId);
      const auto found = keys.find(keyId);
      if (found == keys.end() || found->second.size() != 16) {
        continue;
      }
      const auto cached = sessions.find(keyId);
      if (cached != sessions.end()) {
        if (auto session = cached->second.lock()) {
          return session;
        }
      }
      auto cryptoInfo = std::make_shared<CryptoInfo>();
      cryptoInfo->setMode(CryptoMode::CRYPTO_MODE_AES_CTR);
      cryptoInfo->setKey(found->second);
      cryptoInfo->setIv(std::vector<uint8_t>(16, 0));
      auto session = std::make_shared<ClearKeyDrmSession>(std::move(cryptoInfo));
      sessions[keyId] = session;
      return session;
    }
    if (initData.isEmpty()) {
      return nullptr;
    }
    return std::make_shared<ClearKeyDrmSession>(
        nullptr, DrmSession::State::kError, "ClearKey: no key for the requested KID");
  }

  void releaseSession(const std::shared_ptr<DrmSession>& session) override {
    static_cast<void>(session);
  }

  std::shared_ptr<DrmSessionReference> preacquireSession(const DrmInitData& initData) override {
    auto session = acquireSession(initData);
    if (session == nullptr) {
      return nullptr;
    }
    return std::make_shared<ClearKeyDrmSessionReference>(std::move(session));
  }

  std::vector<uint8_t> getKeyForKID(const std::vector<uint8_t>& keyId) override {
    const auto found = keys.find(toHex(keyId));
    return found != keys.end() && found->second.size() == 16 ? found->second : std::vector<uint8_t>{};
  }

private:
  static std::string toHex(const std::vector<uint8_t>& bytes) {
    std::ostringstream stream;
    for (const uint8_t byte : bytes) {
      stream << std::hex << (byte < 16 ? "0" : "") << static_cast<int>(byte);
    }
    return stream.str();
  }

  std::map<std::string, std::vector<uint8_t>> keys;
  std::map<std::string, std::weak_ptr<DrmSession>> sessions;
};

} // namespace coral

#endif // CORAL_PLAYBACK_DRM_CLEAR_KEY_DRM_SESSION_H
