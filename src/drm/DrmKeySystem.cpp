#include <coral/drm/DrmKeySystem.h>

#include <algorithm>
#include <cctype>

namespace coral {
namespace {

std::string lower(std::string text) {
  std::transform(text.begin(), text.end(), text.begin(),
      [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return text;
}

} // namespace

DrmKeySystem drmKeySystemForType(const std::string& type) {
  const std::string value = lower(type);
  if (value.find("9a04f079") != std::string::npos ||
      value.find("playready") != std::string::npos) {
    return DrmKeySystem::kPlayReady;
  }
  if (value.find("edef8ba9") != std::string::npos ||
      value.find("widevine") != std::string::npos) {
    return DrmKeySystem::kWidevine;
  }
  if (value.find("clearkey") != std::string::npos ||
      value.find("1077efec") != std::string::npos ||
      value.find("e2719d58") != std::string::npos) {
    return DrmKeySystem::kClearKey;
  }
  return DrmKeySystem::kUnknown;
}

DrmKeySystem drmKeySystemForName(const std::string& name) {
  return drmKeySystemForType(name);
}

const char* drmKeySystemUri(const DrmKeySystem keySystem) {
  switch (keySystem) {
    case DrmKeySystem::kWidevine: return "urn:uuid:edef8ba9-79d6-4ace-a3c8-27dcd51d21ed";
    case DrmKeySystem::kPlayReady: return "urn:uuid:9a04f079-9840-4286-ab92-e65be0885f95";
    case DrmKeySystem::kClearKey: return "urn:uuid:1077efec-c0b2-4d02-ace3-3c1e52e2fb4b";
    default: return "";
  }
}

const DrmSchemeInitData* findDrmScheme(
    const DrmInitData& initData, const DrmKeySystem keySystem) {
  if (keySystem == DrmKeySystem::kUnknown) {
    return nullptr;
  }
  for (const auto& scheme : initData.getSchemeData()) {
    if (drmKeySystemForType(scheme.type) == keySystem) {
      return &scheme;
    }
  }
  return nullptr;
}

} // namespace coral
