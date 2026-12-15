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
#ifndef CORAL_PLAYBACK_SOURCE_DASH_MANIFEST_LOADER_H
#define CORAL_PLAYBACK_SOURCE_DASH_MANIFEST_LOADER_H

#include <coral/source/dash/DashManifest.h>

#include <coral/datasource/DataSource.h>

#include <optional>
#include <string>

namespace coral {

/** Loads and parses one DASH MPD from its URL. */
class DashManifestLoader {
public:
  DashManifestLoader(std::string url, AVDataSourceFactory dataSourceFactory);

  [[nodiscard]] std::optional<DashManifest> load() const;
  /** URL used by the next load: the latest MPD Location, or the original URL. */
  [[nodiscard]] const std::string& getCurrentUrl() const;

private:
  void resolveUtcTiming(DashManifest& manifest) const;

  std::string url_;
  mutable std::string nextUrl_;
  AVDataSourceFactory dataSourceFactory_;
};

} // namespace coral

#endif //CORAL_PLAYBACK_SOURCE_DASH_MANIFEST_LOADER_H
