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

#ifndef CORAL_PLAYBACK_DETAILS_VIDEO_FRAME_CONVERTER_H
#define CORAL_PLAYBACK_DETAILS_VIDEO_FRAME_CONVERTER_H

#include <coral/effect/VideoFrameInputNode.h>

#include <coral/media/PixelBuffer.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace coral {

/**
 * Converts a decoded CPU `PixelBuffer` into the effect input's frame description.
 *
 * <p>The player's CPU fallback path is fed by I420, NV12, P010 and packed RGBA/BGRA frames. I420 is
 * handed to the input node without a conversion; NV12 is converted into an internal three-plane I420
 * scratch buffer and P010 into three 16-bit I010 planes because the effect input consumes that
 * planar layout. The pointers in the returned description are only valid until the next `convert`
 * call; `VideoFrameInputNode::submit` copies them synchronously.
 */
class VideoFrameConverter final {
public:
  VideoFrameConverter();
  ~VideoFrameConverter();

  VideoFrameConverter(const VideoFrameConverter&) = delete;
  VideoFrameConverter& operator=(const VideoFrameConverter&) = delete;

  /**
   * Fills @p frame from @p buffer whose CPU planes the caller has already locked.
   *
   * <p>This is the production entry point: the caller owns the `PixelBufferLockGuard` and keeps it
   * alive until the consumer (normally `VideoFrameInputNode::submit`) has copied the planes. Every
   * pointer written to @p frame addresses that locked mapping, so the lock is held for the whole use
   * without being dropped between the conversion and the copy.
   *
   * @param planes     the plane array returned by locking @p buffer for reading.
   * @param planeCount the number of valid entries in @p planes.
   * @param displayWidth/displayHeight The container's display size. Decoders may align their output
   *        above it (1080 becomes 1088), and the padding on the right/bottom is not picture; passing
   *        the display size crops it instead of leaving a green strip. Pass 0 to use the buffer's
   *        own size.
   * @return false when the buffer is null, is a surface format, or has an unsupported pixel layout.
   */
  bool convertLocked(const std::shared_ptr<PixelBuffer>& buffer, const PixelBufferPlane* planes,
    uint32_t planeCount, VideoFrameDesc* frame, int displayWidth = 0, int displayHeight = 0);

  /**
   * Convenience wrapper that locks @p buffer for the duration of the call.
   *
   * <p>The returned plane pointers alias the buffer's CPU storage and stay valid for as long as the
   * caller keeps @p buffer alive. A caller that submits the frame asynchronously, or that shares the
   * buffer with another thread, should use `convertLocked` with a lock guard instead.
   */
  bool convert(const std::shared_ptr<PixelBuffer>& buffer, VideoFrameDesc* frame,
    int displayWidth = 0, int displayHeight = 0);

private:
  /** Scratch storage for an NV12 -> I420 conversion. */
  std::vector<uint8_t> mNv12ToI420;
  /** Scratch storage for a P010 -> I010 (three 16-bit planes) conversion. */
  std::vector<uint16_t> mP010ToI010;
};

} // namespace coral

#endif // CORAL_PLAYBACK_DETAILS_VIDEO_FRAME_CONVERTER_H
