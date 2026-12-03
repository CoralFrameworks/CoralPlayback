#ifndef CORAL_PLAYBACK_DRM_DRM_INIT_DATA_H
#define CORAL_PLAYBACK_DRM_DRM_INIT_DATA_H

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace coral {

/**
 * One initialization data blob of a DRM scheme.
 *
 * <p>This mirrors ExoPlayer's {@code DrmInitData.SchemeData}: the UUID identifies the scheme
 * (Widevine, PlayReady, ClearKey, ...) and the bytes are the PSSH or the scheme-specific
 * initialization data. The sample-level CryptoInfo that a codec consumes is created from a
 * DrmSession acquired with this data.
 */
struct DrmSchemeInitData final {
  std::string type;
  std::vector<uint8_t> data;
  std::vector<uint8_t> keyId;
};

/** The DRM initialization data of a media period, grouped by scheme. */
class DrmInitData final {
public:
  DrmInitData() = default;

  void add(DrmSchemeInitData data) {
    if (!data.data.empty() || !data.keyId.empty()) {
      schemes.push_back(std::move(data));
    }
  }

  [[nodiscard]] bool isEmpty() const { return schemes.empty(); }
  [[nodiscard]] size_t size() const { return schemes.size(); }

  [[nodiscard]] const DrmSchemeInitData& get(size_t index) const { return schemes[index]; }
  [[nodiscard]] const std::vector<DrmSchemeInitData>& getSchemeData() const { return schemes; }

  /** Returns the first scheme whose type contains @p type, or null when it is absent. */
  [[nodiscard]] const DrmSchemeInitData* find(const std::string& type) const {
    for (const auto& scheme : schemes) {
      if (scheme.type.find(type) != std::string::npos) {
        return &scheme;
      }
    }
    return nullptr;
  }

private:
  std::vector<DrmSchemeInitData> schemes;
};

} // namespace coral

#endif // CORAL_PLAYBACK_DRM_DRM_INIT_DATA_H
