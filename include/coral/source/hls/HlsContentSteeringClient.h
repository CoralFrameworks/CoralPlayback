/*
 * Copyright (C) 2026 The Coral Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
#ifndef CORAL_PLAYBACK_SOURCE_HLS_CONTENT_STEERING_CLIENT_H
#define CORAL_PLAYBACK_SOURCE_HLS_CONTENT_STEERING_CLIENT_H

#include <coral/source/hls/HlsContentSteering.h>

#include <coral/datasource/DataSource.h>

#include <chrono>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace coral {

/** Fetches and parses an HLS content-steering manifest. */
class HlsContentSteeringClient final {
public:
  explicit HlsContentSteeringClient(AVDataSourceFactory factory)
      : factory_(std::move(factory)) {
  }

  [[nodiscard]] std::optional<HlsSteeringManifest> fetch(
      const std::string& serverUri, const std::string& pathwayId) const {
    if (serverUri.empty() || factory_ == nullptr) {
      return std::nullopt;
    }
    std::string url = serverUri;
    if (!pathwayId.empty()) {
      url += serverUri.find('?') == std::string::npos ? "?" : "&";
      url += "PATHWAY-ID=" + pathwayId;
    }
    const auto now = std::chrono::steady_clock::now();
    {
      std::lock_guard<std::mutex> lock(cacheMutex_);
      if (cached_.has_value() && cachedUrl_ == url &&
          now - cachedAt_ < std::chrono::seconds(cachedTtlSeconds_)) {
        return cached_;
      }
    }
    auto source = factory_(url);
    if (source == nullptr || !source->open(url)) {
      return std::nullopt;
    }
    std::string body;
    std::vector<uint8_t> buffer(64U * 1024U);
    long position = 0;
    while (true) {
      const int read = source->readAt(position, buffer.data(), 0, buffer.size());
      if (read <= 0) {
        break;
      }
      body.append(reinterpret_cast<const char*>(buffer.data()), static_cast<size_t>(read));
      position += read;
    }
    source->close();
    auto parsed = HlsContentSteeringParser::parse(body);
    if (parsed.has_value() && parsed->ttlSeconds > 0) {
      std::lock_guard<std::mutex> lock(cacheMutex_);
      cached_ = parsed;
      cachedUrl_ = url;
      cachedAt_ = now;
      cachedTtlSeconds_ = parsed->ttlSeconds;
    }
    return parsed;
  }

private:
  AVDataSourceFactory factory_;
  mutable std::mutex cacheMutex_;
  mutable std::optional<HlsSteeringManifest> cached_;
  mutable std::string cachedUrl_;
  mutable std::chrono::steady_clock::time_point cachedAt_{};
  mutable int64_t cachedTtlSeconds_ = 0;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_HLS_CONTENT_STEERING_CLIENT_H
