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

#ifndef CORAL_PLAYBACK_FFMPEG_THUMBNAIL_PROVIDER_H
#define CORAL_PLAYBACK_FFMPEG_THUMBNAIL_PROVIDER_H

#include <coral/playback/Thumbnail.h>

#include <cstdint>
#include <memory>
#include <string>

namespace coral {

/**
 * A thumbnail provider backed by FFmpeg's demuxer, video decoders and scaler.
 *
 * <p>It opens the media with {@code libavformat}, seeks to the requested position, decodes the first
 * video frame there and converts it into a CPU BGRA PixelBuffer of at most the requested size. It is
 * the fallback for the containers and codecs the platform thumbnail service cannot read, and it is
 * the platform-independent provider on a host that has no such service.
 *
 * <p>This class is only usable when the CoralMedia checkout that CoralPlayback links built its FFmpeg
 * module, i.e. when that checkout was configured with {@code -DCORAL_SUPPORTS_FFMPEG=ON} and
 * {@code FFmpeg::ffmpeg} is available. A build without it still compiles this class, but
 * {@link #isAvailable} returns false and {@link #create} returns null; callers that do not care about
 * the difference use {@link ThumbnailProvider::create} instead.
 *
 * <p>Requests are serialized on one worker thread and coalesced like the platform providers: a new
 * request replaces one that has not started, and the callback of a superseded or cancelled request is
 * not invoked.
 */
class FfmpegThumbnailProvider final : public ThumbnailProvider {
public:
  /** Returns whether this build compiled the provider against FFmpeg. */
  static bool isAvailable() noexcept;

  /**
   * Creates the provider, or null when this build has no FFmpeg support or an argument is invalid.
   */
  static std::shared_ptr<FfmpegThumbnailProvider> create(
      std::string url, uint32_t maxWidth = 320, uint32_t maxHeight = 180);

  ~FfmpegThumbnailProvider() override;

  FfmpegThumbnailProvider(const FfmpegThumbnailProvider&) = delete;
  FfmpegThumbnailProvider& operator=(const FfmpegThumbnailProvider&) = delete;

  void requestThumbnail(int64_t positionUs, Callback callback) override;

  void cancel() override;

private:
  FfmpegThumbnailProvider(std::string url, uint32_t maxWidth, uint32_t maxHeight);

  struct State;
  std::shared_ptr<State> mState;
};

} // namespace coral

#endif // CORAL_PLAYBACK_FFMPEG_THUMBNAIL_PROVIDER_H
