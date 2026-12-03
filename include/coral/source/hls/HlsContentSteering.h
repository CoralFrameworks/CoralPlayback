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
#ifndef CORAL_PLAYBACK_SOURCE_HLS_CONTENT_STEERING_H
#define CORAL_PLAYBACK_SOURCE_HLS_CONTENT_STEERING_H

#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

namespace coral {

/** The subset of an HLS content-steering manifest the source needs. */
struct HlsSteeringManifest final {
  int version = 0;
  int64_t ttlSeconds = 0;
  std::vector<std::string> pathwayPriority;
};

/** Parses the JSON returned by an `EXT-X-CONTENT-STEERING` server. */
class HlsContentSteeringParser final {
public:
  [[nodiscard]] static std::optional<HlsSteeringManifest> parse(const std::string& json) {
    HlsSteeringManifest manifest;
    const size_t version = json.find("\"VERSION\"");
    if (version != std::string::npos) {
      const size_t colon = json.find(':', version);
      manifest.version = colon == std::string::npos ? 0 : std::atoi(json.c_str() + colon + 1);
    }
    const size_t ttl = json.find("\"TTL\"");
    if (ttl != std::string::npos) {
      const size_t colon = json.find(':', ttl);
      manifest.ttlSeconds = colon == std::string::npos ? 0 : std::atoll(json.c_str() + colon + 1);
    }
    const size_t priority = json.find("\"PATHWAY-PRIORITY\"");
    if (priority == std::string::npos) {
      return std::nullopt;
    }
    const size_t arrayStart = json.find('[', priority);
    const size_t arrayEnd = arrayStart == std::string::npos
        ? std::string::npos
        : json.find(']', arrayStart);
    if (arrayStart == std::string::npos || arrayEnd == std::string::npos) {
      return std::nullopt;
    }
    size_t position = arrayStart + 1;
    while (position < arrayEnd) {
      const size_t quote = json.find('"', position);
      if (quote == std::string::npos || quote >= arrayEnd) {
        break;
      }
      const size_t close = json.find('"', quote + 1);
      if (close == std::string::npos || close >= arrayEnd) {
        break;
      }
      manifest.pathwayPriority.push_back(json.substr(quote + 1, close - quote - 1));
      position = close + 1;
    }
    return manifest;
  }
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_HLS_CONTENT_STEERING_H
