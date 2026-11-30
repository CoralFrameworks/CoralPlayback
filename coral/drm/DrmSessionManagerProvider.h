#ifndef CORAL_PLAYBACK_DRM_SESSION_MANAGER_PROVIDER_H
#define CORAL_PLAYBACK_DRM_SESSION_MANAGER_PROVIDER_H

#include <coral/drm/DrmInitData.h>
#include <coral/drm/DrmKeySystem.h>
#include <coral/drm/DrmSession.h>

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

namespace coral {

/**
 * Resolves the DrmSessionManager for one DrmInitData.
 *
 * <p>Counterpart of ExoPlayer's {@code DrmSessionManagerProvider}. The provider, not the media
 * source, decides which platform DRM backend handles PlayReady, Widevine or ClearKey. Coral does
 * not implement those key systems itself.
 */
class DrmSessionManagerProvider {
public:
  virtual ~DrmSessionManagerProvider() = default;

  /** Returns the manager for {@code initData}, or null when the content is not supported. */
  [[nodiscard]] virtual std::shared_ptr<DrmSessionManager> get(
      const DrmInitData& initData) = 0;
};

/** Provider that always returns one already-created manager. */
class DefaultDrmSessionManagerProvider final : public DrmSessionManagerProvider {
public:
  explicit DefaultDrmSessionManagerProvider(
      std::shared_ptr<DrmSessionManager> manager = nullptr)
      : manager_(std::move(manager)) {
  }

  void setDrmSessionManager(std::shared_ptr<DrmSessionManager> manager) {
    manager_ = std::move(manager);
  }

  [[nodiscard]] std::shared_ptr<DrmSessionManager> get(const DrmInitData&) override {
    return manager_;
  }

private:
  std::shared_ptr<DrmSessionManager> manager_;
};

/**
 * Provider backed by a platform factory.
 *
 * <p>The application supplies the factory, e.g. on Windows it returns
 * {@code WindowsDrmSessionManager::create("com.microsoft.playready", callback)}. An Android or
 * another platform backend can supply its own factory without changing the media sources.
 */
class PlatformDrmSessionManagerProvider final : public DrmSessionManagerProvider {
public:
  using Factory = std::function<std::shared_ptr<DrmSessionManager>(
      DrmKeySystem keySystem, const DrmInitData& initData)>;

  explicit PlatformDrmSessionManagerProvider(Factory factory = nullptr)
      : factory_(std::move(factory)) {
  }

  void setFactory(Factory factory) {
    std::lock_guard<std::mutex> lock(mutex_);
    factory_ = std::move(factory);
    managers_.clear();
  }

  [[nodiscard]] std::shared_ptr<DrmSessionManager> get(const DrmInitData& initData) override {
    DrmKeySystem keySystem = DrmKeySystem::kUnknown;
    for (const auto& scheme : initData.getSchemeData()) {
      const DrmKeySystem candidate = drmKeySystemForType(scheme.type);
      if (candidate != DrmKeySystem::kUnknown) {
        keySystem = candidate;
        break;
      }
    }
    if (keySystem == DrmKeySystem::kUnknown) {
      return nullptr;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const auto cached = managers_.find(keySystem);
    if (cached != managers_.end()) {
      return cached->second;
    }
    if (factory_ == nullptr) {
      return nullptr;
    }
    auto manager = factory_(keySystem, initData);
    if (manager != nullptr) {
      managers_[keySystem] = manager;
    }
    return manager;
  }

private:
  std::mutex mutex_;
  Factory factory_;
  std::map<DrmKeySystem, std::shared_ptr<DrmSessionManager>> managers_;
};

} // namespace coral

#endif // CORAL_PLAYBACK_DRM_SESSION_MANAGER_PROVIDER_H
