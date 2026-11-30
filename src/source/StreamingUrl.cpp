#include <coral/source/StreamingUrl.h>

#include <algorithm>
#include <cctype>

namespace coral {
namespace {

std::string lower(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(),
      [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return value;
}

bool endsWith(const std::string& value, const std::string& suffix) {
  return value.size() >= suffix.size() &&
      value.compare(value.size() - suffix.size(), suffix.size(), suffix) == 0;
}

} // namespace

StreamingUrlType classifyStreamingUrl(const std::string& url) {
  const std::string normalized = lower(url);
  if (normalized.find("format=m3u8-aapl") != std::string::npos) {
    return StreamingUrlType::kHls;
  }
  if (normalized.find("format=mpd-time-csf") != std::string::npos) {
    return StreamingUrlType::kDash;
  }
  if (normalized.find(".ism/manifest") != std::string::npos) {
    return StreamingUrlType::kSmoothStreaming;
  }
  const std::string path = normalized.substr(0, normalized.find_first_of("?#"));
  if (endsWith(path, ".m3u8")) {
    return StreamingUrlType::kHls;
  }
  if (endsWith(path, ".mpd")) {
    return StreamingUrlType::kDash;
  }
  return StreamingUrlType::kProgressive;
}

} // namespace coral
