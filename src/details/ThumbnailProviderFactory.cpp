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

#include <coral/playback/Thumbnail.h>

#include <coral/playback/FallbackThumbnailProvider.h>
#include <coral/playback/FfmpegThumbnailProvider.h>
#include <coral/playback/NullThumbnailProvider.h>

#include <utility>

#if defined(_WIN32)
#include <coral/playback/win32/WindowsThumbnailProvider.h>
#elif defined(__APPLE__)
#include <coral/playback/apple/AppleThumbnailProvider.h>
#endif

namespace coral {

std::shared_ptr<ThumbnailProvider>
ThumbnailProvider::create(const std::string& url, const uint32_t maxWidth, const uint32_t maxHeight) {
  if (url.empty() || maxWidth == 0 || maxHeight == 0) {
    return nullptr;
  }
  std::shared_ptr<ThumbnailProvider> provider;
#if defined(_WIN32)
  provider = WindowsThumbnailProvider::create(url, maxWidth, maxHeight);
#elif defined(__APPLE__)
  provider = AppleThumbnailProvider::create(url, maxWidth, maxHeight);
#endif

  // Without Ffmpeg this is null and the platform provider (or the null provider below) is used.
  auto fallbackProvider = FfmpegThumbnailProvider::create(url, maxWidth, maxHeight);

  if (provider != nullptr) {
    return FallbackThumbnailProvider::create(std::move(provider), std::move(fallbackProvider));
  }
  if (fallbackProvider != nullptr) {
    return fallbackProvider;
  }
  return NullThumbnailProvider::create();
}

} // namespace coral
