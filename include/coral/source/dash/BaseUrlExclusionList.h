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
#ifndef CORAL_PLAYBACK_SOURCE_DASH_BASE_URL_EXCLUSION_LIST_H
#define CORAL_PLAYBACK_SOURCE_DASH_BASE_URL_EXCLUSION_LIST_H

#include <algorithm>
#include <string>
#include <vector>

namespace coral {

/**
 * Tracks DASH BaseURLs that failed, so a later selection can use the next alternative.
 *
 * <p>Counterpart of ExoPlayer's {@code BaseUrlExclusionList}. The list is deliberately simple:
 * exclusion is per normalized BaseURL string, and selection returns the first non-excluded URL.
 */
class BaseUrlExclusionList final {
public:
  void exclude(const std::string& baseUrl) {
    if (baseUrl.empty()) {
      return;
    }
    if (std::find(excluded_.begin(), excluded_.end(), baseUrl) == excluded_.end()) {
      excluded_.push_back(baseUrl);
    }
  }

  [[nodiscard]] bool isExcluded(const std::string& baseUrl) const {
    return std::find(excluded_.begin(), excluded_.end(), baseUrl) != excluded_.end();
  }

  /** Returns the first non-excluded URL, or an empty string when all alternatives are excluded. */
  [[nodiscard]] std::string select(const std::vector<std::string>& alternatives) const {
    for (const auto& alternative : alternatives) {
      if (!alternative.empty() && !isExcluded(alternative)) {
        return alternative;
      }
    }
    return {};
  }

  void clear() { excluded_.clear(); }
  [[nodiscard]] size_t size() const { return excluded_.size(); }

private:
  std::vector<std::string> excluded_;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_DASH_BASE_URL_EXCLUSION_LIST_H
