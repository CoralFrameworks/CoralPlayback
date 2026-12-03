#ifndef CORAL_PLAYBACK_DRM_KEY_SYSTEM_H
#define CORAL_PLAYBACK_DRM_KEY_SYSTEM_H

#include <coral/drm/DrmInitData.h>

#include <string>

namespace coral {

/** Canonical key systems recognized by the playback DRM mapping. */
enum class DrmKeySystem {
  kUnknown,
  kWidevine,
  kPlayReady,
  kClearKey,
};

/** Maps a DrmInitData scheme type or a platform key-system name to a canonical key system. */
[[nodiscard]] DrmKeySystem drmKeySystemForType(const std::string& type);

/** Maps a key system name (e.g. "com.microsoft.playready") to a canonical key system. */
[[nodiscard]] DrmKeySystem drmKeySystemForName(const std::string& name);

/** Returns the DASH/HLS-compatible system identifier of a canonical key system. */
[[nodiscard]] const char* drmKeySystemUri(DrmKeySystem keySystem);

/** Returns the first scheme of @p initData that belongs to @p keySystem, or null. */
[[nodiscard]] const DrmSchemeInitData* findDrmScheme(
    const DrmInitData& initData, DrmKeySystem keySystem);

} // namespace coral

#endif // CORAL_PLAYBACK_DRM_KEY_SYSTEM_H
