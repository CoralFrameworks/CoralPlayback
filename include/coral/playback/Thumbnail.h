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

#ifndef CORAL_PLAYBACK_THUMBNAIL_H
#define CORAL_PLAYBACK_THUMBNAIL_H

#include <coral/media/PixelBufferHandle.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace coral {

/** One decoded thumbnail frame at a media position. */
struct Thumbnail {
  /** The media position the thumbnail was decoded at, in microseconds. */
  int64_t positionUs = 0;

  /**
   * The decoded frame, or null when the provider could not produce one.
   *
   * <p>The handle is platform-neutral: a macOS provider exposes the IOSurface, a Windows provider a
   * D3D11 texture, and a CPU provider locked planes.
   */
  std::shared_ptr<PixelBuffer> frame;
};

/**
 * Produces thumbnail frames for a seek preview.
 *
 * <p>A player application can install a provider backed by its own decoder or platform thumbnail
 * service; the player only owns the lifetime and the cancellation of the requests. The provider's
 * callback may run on any thread chosen by the provider.
 */
class ThumbnailProvider {
public:
  using Callback = std::function<void(Thumbnail)>;

  /**
   * Creates the provider a host uses for one media file, without a platform branch.
   *
   * <p>On Windows the result is backed by the Media Foundation source reader, and on Apple platforms by
   * AVFoundation's {@code AVAssetImageGenerator}. When the CoralMedia checkout that CoralPlayback links
   * was configured with {@code -DCORAL_SUPPORTS_FFMPEG=ON}, the platform provider is composed with an
   * FFmpeg fallback: a request the platform cannot decode (an unsupported container, codec or file) is
   * answered by FFmpeg instead. A build with neither a platform service nor FFmpeg gets a null-object
   * provider that completes requests without a frame, so a caller never has to test the result for
   * null before requesting.
   *
   * <p>This is the entry point an application should use; it must not include a platform header or
   * branch on {@code _WIN32}/{@code __APPLE__} to create a provider.
   *
   * @param url The media location: a local path or a URL FFmpeg/the platform can open.
   * @param maxWidth The maximum width of the decoded frame, in pixels. Must not be zero.
   * @param maxHeight The maximum height of the decoded frame, in pixels. Must not be zero.
   * @return A provider, or null when @p url is empty or a dimension is zero.
   */
  static std::shared_ptr<ThumbnailProvider>
  create(const std::string& url, uint32_t maxWidth = 320, uint32_t maxHeight = 180);

  virtual ~ThumbnailProvider() = default;

  /** Requests one thumbnail; a provider may coalesce or cancel earlier requests. */
  virtual void requestThumbnail(int64_t positionUs, Callback callback) = 0;

  /**
   * Warms the cache for a position without delivering a frame. Providers that have no prefetch
   * capability keep the default no-op.
   */
  virtual void prefetch(int64_t positionUs) {
    static_cast<void>(positionUs);
  }

  /** Drops queued prefetches while leaving user requests and the in-flight request alone. */
  virtual void cancelPrefetch() {
  }

  /** Cancels outstanding requests; called when the player is released. */
  virtual void cancel() {}
};

} // namespace coral

#endif // CORAL_PLAYBACK_THUMBNAIL_H
