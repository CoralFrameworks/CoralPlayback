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
#include <coral/source/dash/DashManifestLoader.h>

#include <chrono>
#include <cctype>
#include <utility>
#include <vector>

namespace coral {
namespace {

int64_t localNowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string trim(const std::string& value) {
  size_t begin = 0;
  while (begin < value.size() && std::isspace(static_cast<unsigned char>(value[begin])) != 0) {
    ++begin;
  }
  size_t end = value.size();
  while (end > begin && std::isspace(static_cast<unsigned char>(value[end - 1])) != 0) {
    --end;
  }
  return value.substr(begin, end - begin);
}

std::optional<std::string> readText(const std::string& url,
    const AVDataSourceFactory& dataSourceFactory) {
  if (url.empty() || dataSourceFactory == nullptr) {
    return std::nullopt;
  }
  auto dataSource = dataSourceFactory(url);
  if (dataSource == nullptr || !dataSource->open(url)) {
    return std::nullopt;
  }
  std::vector<uint8_t> data;
  std::vector<uint8_t> chunk(16U * 1024U);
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
  if (data.empty()) {
    return std::nullopt;
  }
  return std::string(data.begin(), data.end());
}

} // namespace

DashManifestLoader::DashManifestLoader(std::string url,
    AVDataSourceFactory dataSourceFactory)
    : url_(std::move(url)), dataSourceFactory_(std::move(dataSourceFactory)) {
}

std::optional<DashManifest> DashManifestLoader::load() const {
  if (url_.empty() || dataSourceFactory_ == nullptr) {
    return std::nullopt;
  }
  const std::string effectiveUrl = nextUrl_.empty() ? url_ : nextUrl_;
  auto dataSource = dataSourceFactory_(effectiveUrl);
  if (dataSource == nullptr || !dataSource->open(effectiveUrl)) {
    return std::nullopt;
  }
  std::vector<uint8_t> data;
  std::vector<uint8_t> chunk(64U * 1024U);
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
  if (data.empty()) {
    return std::nullopt;
  }
  auto manifest = DashManifestParser::parse(effectiveUrl, std::string(data.begin(), data.end()));
  if (manifest.representations.empty()) {
    return std::nullopt;
  }
  resolveUtcTiming(manifest);
  nextUrl_ = manifest.location.empty() ? url_ : manifest.location;
  return manifest;
}

const std::string& DashManifestLoader::getCurrentUrl() const {
  return nextUrl_.empty() ? url_ : nextUrl_;
}

void DashManifestLoader::resolveUtcTiming(DashManifest& manifest) const {
  const auto tryTiming = [this, &manifest](const std::string& scheme,
      const std::string& value) -> bool {
    if (scheme.empty() || value.empty()) {
      return false;
    }
    std::string timestamp = value;
    if (scheme.find(":http-iso:") != std::string::npos ||
        scheme.find(":http-xsdate:") != std::string::npos) {
      const auto body = readText(value, dataSourceFactory_);
      if (!body.has_value()) {
        return false;
      }
      timestamp = trim(*body);
    } else if (scheme.find(":direct:") == std::string::npos) {
      return false;
    }
    const int64_t serverNowMs = DashManifestParser::parseUtcDateTimeMs(timestamp);
    if (serverNowMs < 0) {
      return false;
    }
    manifest.utcTimingOffsetMs = serverNowMs - localNowMs();
    manifest.utcTimingResolved = true;
    return true;
  };

  if (!manifest.utcTimings.empty()) {
    for (const auto& timing : manifest.utcTimings) {
      if (tryTiming(timing.schemeIdUri, timing.value)) {
        return;
      }
    }
    return;
  }
  tryTiming(manifest.utcTimingSchemeIdUri, manifest.utcTimingValue);
}

} // namespace coral
