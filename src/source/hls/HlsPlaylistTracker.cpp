#include "HlsPlaylistTracker.h"

#include <chrono>
#include <thread>
#include <utility>
#include <vector>

namespace coral {
namespace {

constexpr size_t kReadChunkSize = 64U * 1024U;

std::vector<uint8_t> readAll(const std::string& url,
    const AVDataSourceFactory& dataSourceFactory) {
  if (dataSourceFactory == nullptr) {
    return {};
  }
  auto dataSource = dataSourceFactory(url);
  if (dataSource == nullptr || !dataSource->open(url)) {
    return {};
  }
  std::vector<uint8_t> data;
  std::vector<uint8_t> chunk(kReadChunkSize);
  long position = 0;
  while (true) {
    const int read = dataSource->readAt(position, chunk.data(), 0, chunk.size());
    if (read <= 0) {
      break;
    }
    data.insert(data.end(), chunk.begin(), chunk.begin() + read);
    position += read;
  }
  dataSource->close();
  return data;
}

} // namespace

HlsPlaylistTracker::HlsPlaylistTracker(std::string url,
    AVDataSourceFactory dataSourceFactory)
    : url_(std::move(url)),
      dataSourceFactory_(std::move(dataSourceFactory)),
      activeUrl_(url_) {}

HlsPlaylistTracker::HlsPlaylistTracker(std::string primaryUrl,
    std::vector<std::string> redundantUrls,
    AVDataSourceFactory dataSourceFactory)
    : url_(std::move(primaryUrl)),
      redundantUrls_(std::move(redundantUrls)),
      dataSourceFactory_(std::move(dataSourceFactory)),
      activeUrl_(url_) {}

HlsPlaylist HlsPlaylistTracker::loadFrom(const std::string& url) const {
  const std::vector<uint8_t> data = readAll(url, dataSourceFactory_);
  if (data.empty()) {
    return {};
  }
  return HlsPlaylistParser::parse(url, std::string(data.begin(), data.end()));
}

HlsPlaylist HlsPlaylistTracker::load() const {
  HlsPlaylist playlist = loadFrom(url_);
  if (!playlist.master && playlist.segments.empty()) {
    for (const auto& redundant : redundantUrls_) {
      playlist = loadFrom(redundant);
      if (playlist.master || !playlist.segments.empty()) {
        remember(playlist, true);
        return playlist;
      }
    }
    return hasPlaylist_ ? lastPlaylist_ : HlsPlaylist{};
  }
  remember(playlist, false);
  return playlist;
}

void HlsPlaylistTracker::remember(const HlsPlaylist& playlist,
    const bool fromRedundant) const {
  lastPlaylist_ = playlist;
  hasPlaylist_ = true;
  usingRedundant_ = fromRedundant;
  activeUrl_ = fromRedundant && !redundantUrls_.empty() ? redundantUrls_.front() : url_;
  lastLoadTime_ = std::chrono::steady_clock::now();
}

bool HlsPlaylistTracker::hasPlaylist() const {
  return hasPlaylist_;
}

bool HlsPlaylistTracker::isStale() const {
  if (!hasPlaylist_) {
    return false;
  }
  const int64_t targetUs = lastPlaylist_.targetDurationUs > 0
      ? lastPlaylist_.targetDurationUs
      : 2'000'000;
  return std::chrono::steady_clock::now() - lastLoadTime_ >
      std::chrono::microseconds(targetUs * 3);
}

HlsPlaylist HlsPlaylistTracker::getLastPlaylist() const {
  return lastPlaylist_;
}

const std::string& HlsPlaylistTracker::getActiveUrl() const {
  return activeUrl_;
}

std::string HlsPlaylistTracker::buildBlockingUrl(const std::string& url,
    const int64_t mediaSequence, const int64_t partIndex, const bool skip,
    const std::string& skipValue) {
  std::string result = url;
  result += result.find('?') == std::string::npos ? '?' : '&';
  result += "_HLS_msn=" + std::to_string(mediaSequence);
  result += "&_HLS_part=" + std::to_string(partIndex);
  if (skip) {
    result += "&_HLS_skip=" + skipValue;
  }
  return result;
}

HlsPlaylist HlsPlaylistTracker::loadBlocking(const int64_t mediaSequence,
    const int64_t partIndex, const int timeoutMs, const bool skip,
    const std::string& skipValue) const {
  const std::string baseUrl = activeUrl_.empty() ? url_ : activeUrl_;
  const std::string blockingUrl =
      buildBlockingUrl(baseUrl, mediaSequence, partIndex, skip, skipValue);
  const auto deadline = std::chrono::steady_clock::now() +
      std::chrono::milliseconds(timeoutMs > 0 ? timeoutMs : 1000);
  while (std::chrono::steady_clock::now() < deadline) {
    const std::vector<uint8_t> data = readAll(blockingUrl, dataSourceFactory_);
    if (!data.empty()) {
      HlsPlaylist playlist =
          HlsPlaylistParser::parse(blockingUrl, std::string(data.begin(), data.end()));
      remember(playlist, baseUrl != url_);
      return playlist;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }
  return hasPlaylist_ ? lastPlaylist_ : HlsPlaylist{};
}

} // namespace coral