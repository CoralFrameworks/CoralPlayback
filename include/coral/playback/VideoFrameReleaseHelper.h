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

#ifndef CORAL_PLAYBACK_VIDEO_FRAME_RELEASE_HELPER_H
#define CORAL_PLAYBACK_VIDEO_FRAME_RELEASE_HELPER_H

#include <cstdint>
#include <memory>

namespace coral {

/**
 * Supplies the display's current vertical-blank timing.
 *
 * <p>Implementations may be called from the thread that renders video, so they must be safe to call
 * concurrently with the platform's display-link callback. A sample is a snapshot: the helper only
 * needs one recent VSync time and the display's frame duration.
 */
class VsyncSampler {
 public:
  virtual ~VsyncSampler() = default;

  /**
   * Writes the most recent VSync time and the display's frame interval.
   *
   * @param vsyncTimeNs The VSync timestamp in the same time base as
   *     `SystemClock::CurrentTimeNanos()`, in nanoseconds.
   * @param vsyncDurationNs The display's refresh interval, in nanoseconds.
   * @return false until the platform has sampled at least two VSyncs or when the display is gone.
   */
  virtual bool sample(int64_t& vsyncTimeNs, int64_t& vsyncDurationNs) = 0;
};

/**
 * Adjusts the time at which a video frame is released to the display.
 *
 * <p>This is the C++ counterpart of ExoPlayer's `VideoFrameReleaseHelper`. It does not change a
 * frame's presentation timestamp. It changes when the frame is submitted so that
 *
 * <ul>
 *   <li>consecutive releases keep the source frame duration instead of following the media clock's
 *       small tick-by-tick changes, and</li>
 *   <li>a release that is close to a VSync lands just before that VSync, so the frame is picked up
 *       by the display's next refresh rather than missing it and waiting a whole extra interval.</li>
 * </ul>
 *
 * <p>The adjustment is bounded. A release time is never moved by more than {@link kMaxAdjustmentNs}
 * without the VSync alignment, and if the candidate would move it farther the smoothing history is
 * discarded. The VSync lookup additionally uses a hysteresis offset so a frame rate whose releases
 * sit halfway between two refreshes does not alternate between them.
 *
 * <p>This helper cannot make 25 fps content play at 60 fps. A 25 fps source still needs 2 or 3
 * refresh intervals per frame on a 60 Hz display; the helper removes the extra 1/4-interval
 * outliers and phase drift, not the fundamental 2:3 cadence.
 */
class VideoFrameReleaseHelper {
 public:
  /** The maximum non-VSync adjustment, matching ExoPlayer. */
  static constexpr int64_t kMaxAdjustmentNs = 20'000'000;

  /** Release this far before the target VSync, as a percentage of the VSync duration. */
  static constexpr int64_t kVsyncOffsetPercentage = 80;

  /** A frame duration or index is unknown. */
  static constexpr int64_t kTimeUnset = -1;

  explicit VideoFrameReleaseHelper(std::shared_ptr<VsyncSampler> sampler = nullptr);
  ~VideoFrameReleaseHelper();

  VideoFrameReleaseHelper(const VideoFrameReleaseHelper&) = delete;
  VideoFrameReleaseHelper& operator=(const VideoFrameReleaseHelper&) = delete;

  /** Replaces the VSync source; null disables VSync alignment but keeps timestamp smoothing. */
  void setVsyncSampler(std::shared_ptr<VsyncSampler> sampler);

  /** Starts a playback session and clears the previous frame history. */
  void onStarted();

  /** Stops playback and clears the frame history. */
  void onStopped();

  /** Clears the frame history after a seek or a position discontinuity. */
  void onPositionReset();

  /** Updates the playback speed used to extrapolate frame durations. */
  void setPlaybackSpeed(float playbackSpeed);

  /**
   * Adjusts a frame's release time.
   *
   * @param releaseTimeNs The unadjusted release time in the same time base as
   *     `SystemClock::CurrentTimeNanos()`, in nanoseconds.
   * @param presentationTimeUs The frame's media presentation timestamp, in microseconds.
   * @param frameDurationNs The fixed frame duration in nanoseconds, or {@link kTimeUnset} when
   *     unknown.
   * @param frameIndex A monotonically increasing frame index, or {@link kTimeUnset} when unknown.
   * @return The adjusted release time, in the same time base as @p releaseTimeNs.
   */
  [[nodiscard]] int64_t adjustReleaseTime(int64_t releaseTimeNs, int64_t presentationTimeUs,
          int64_t frameDurationNs, int64_t frameIndex);

 private:
  struct Impl;
  std::unique_ptr<Impl> mImpl;
};

} // namespace coral

#endif // CORAL_PLAYBACK_VIDEO_FRAME_RELEASE_HELPER_H
