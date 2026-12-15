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

#ifndef CORAL_PLAYBACK_VIDEO_RENDER_STATS_H
#define CORAL_PLAYBACK_VIDEO_RENDER_STATS_H

#include <cstdint>
#include <string>

namespace coral {

/**
 * Diagnostics for one video renderer.
 *
 * <p>This is the video counterpart of {@link AudioRendererStats}: what a player's statistics panel
 * needs to answer "which decoder is running, is it hardware, and how many frames did it lose". The
 * decoder name and the hardware flag describe the decoder the renderer is currently using (a
 * fallback from a platform decoder to the software one updates them), so a forced software decode
 * is visible instead of being inferred from the requested preference.
 */
struct VideoRendererStats {
  /** The renderer index in the player's renderer list. */
  int rendererIndex = 0;

  /** Whether the renderer is currently enabled. */
  bool enabled = false;

  /** The decoder's class name, e.g. `D3D11VAVideoDecoder` or `SimpleVideoDecoder`. */
  std::string decoderName;

  /** Whether that decoder currently runs on a hardware accelerator. */
  bool hardwareAccelerated = false;

  int decoderInitCount = 0;
  int decoderReleaseCount = 0;
  int inputBufferCount = 0;
  int renderedOutputBufferCount = 0;
  int skippedOutputBufferCount = 0;
  int droppedBufferCount = 0;
  /** The longest run of dropped frames without a rendered frame in between. */
  int maxConsecutiveDroppedBufferCount = 0;
  int droppedToKeyframeCount = 0;
  /** Sum of the per-frame processing offsets; a negative total means frames arrive late. */
  int64_t totalVideoFrameProcessingOffsetUs = 0;
  int videoFrameProcessingOffsetCount = 0;
};

} // namespace coral

#endif // CORAL_PLAYBACK_VIDEO_RENDER_STATS_H
