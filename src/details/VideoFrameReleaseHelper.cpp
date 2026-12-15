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

#include <coral/playback/VideoFrameReleaseHelper.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace coral {
namespace {

/** ExoPlayer's `C.INDEX_UNSET`. */
constexpr int64_t kIndexUnset = -1;

/** The maximum distance a VSync-aligned result may sit from the unadjusted release. */
int64_t absoluteDifference(const int64_t left, const int64_t right) noexcept {
  if (left >= right) return left - right;
  return right - left;
}

} // namespace

struct VideoFrameReleaseHelper::Impl {
  std::shared_ptr<VsyncSampler> sampler;

  float playbackSpeed = 1.0f;

  int64_t lastAdjustedFrameIndex = kIndexUnset;
  int64_t lastAdjustedReleaseTimeNs = 0;
  int64_t lastAdjustedPresentationTimeUs = kTimeUnset;

  int64_t pendingLastAdjustedFrameIndex = kIndexUnset;
  int64_t pendingLastAdjustedReleaseTimeNs = 0;
  int64_t pendingLastPresentationTimeUs = kTimeUnset;

  int64_t lastVsyncHysteresisOffsetNs = 0;
  int64_t pendingVsyncHysteresisOffsetNs = 0;

  void resetAdjustment() noexcept {
    lastAdjustedFrameIndex = kIndexUnset;
    lastAdjustedReleaseTimeNs = 0;
    lastAdjustedPresentationTimeUs = kTimeUnset;
    pendingLastAdjustedFrameIndex = kIndexUnset;
    pendingLastAdjustedReleaseTimeNs = 0;
    pendingLastPresentationTimeUs = kTimeUnset;
    lastVsyncHysteresisOffsetNs = 0;
    pendingVsyncHysteresisOffsetNs = 0;
  }

  /** Commits the values of the previous call once the caller moves to another frame. */
  void commitPendingFrame(const int64_t presentationTimeUs) noexcept {
    if (presentationTimeUs == pendingLastPresentationTimeUs) return;
    lastAdjustedFrameIndex = pendingLastAdjustedFrameIndex;
    lastAdjustedReleaseTimeNs = pendingLastAdjustedReleaseTimeNs;
    lastAdjustedPresentationTimeUs = pendingLastPresentationTimeUs;
    lastVsyncHysteresisOffsetNs = pendingVsyncHysteresisOffsetNs;
  }

  [[nodiscard]] int64_t findClosestVsyncAndUpdateHysteresis(const int64_t releaseTimeNs,
          const int64_t sampledVsyncTimeNs, const int64_t vsyncDurationNs) noexcept {
    const int64_t vsyncCount = (releaseTimeNs - sampledVsyncTimeNs) / vsyncDurationNs;
    const int64_t snappedTimeNs = sampledVsyncTimeNs + vsyncDurationNs * vsyncCount;

    int64_t snappedBeforeNs = snappedTimeNs;
    int64_t snappedAfterNs = snappedTimeNs;
    if (releaseTimeNs <= snappedTimeNs) {
      snappedBeforeNs = snappedTimeNs - vsyncDurationNs;
      snappedAfterNs = snappedTimeNs;
    } else {
      snappedBeforeNs = snappedTimeNs;
      snappedAfterNs = snappedTimeNs + vsyncDurationNs;
    }

    const int64_t snappedAfterDiffNs = snappedAfterNs - releaseTimeNs;
    const int64_t snappedBeforeDiffNs = releaseTimeNs - snappedBeforeNs;

    // A frame rate such as 60 fps on a 90 Hz panel oscillates between clear and ambiguous VSync
    // matches. Only stabilize the decision when the two candidates are close enough to matter.
    const int64_t snappedDiffsDiffNs =
            absoluteDifference(snappedAfterDiffNs, snappedBeforeDiffNs);
    const bool shouldEvaluateHysteresis = snappedDiffsDiffNs < vsyncDurationNs / 2;
    if (shouldEvaluateHysteresis) {
      const int64_t hysteresisRangeNs = vsyncDurationNs / 4;
      const bool isInHysteresisRange = snappedDiffsDiffNs < hysteresisRangeNs;
      if (isInHysteresisRange) {
        if (lastVsyncHysteresisOffsetNs != 0) {
          pendingVsyncHysteresisOffsetNs = lastVsyncHysteresisOffsetNs;
        } else {
          pendingVsyncHysteresisOffsetNs =
                  snappedAfterDiffNs < snappedBeforeDiffNs ? -hysteresisRangeNs
                                                           : hysteresisRangeNs;
        }
      } else {
        pendingVsyncHysteresisOffsetNs = 0;
      }
    } else {
      pendingVsyncHysteresisOffsetNs = lastVsyncHysteresisOffsetNs;
    }

    return snappedAfterDiffNs + pendingVsyncHysteresisOffsetNs < snappedBeforeDiffNs
                   ? snappedAfterNs
                   : snappedBeforeNs;
  }
};

VideoFrameReleaseHelper::VideoFrameReleaseHelper(std::shared_ptr<VsyncSampler> sampler)
    : mImpl(std::make_unique<Impl>()) {
  mImpl->sampler = std::move(sampler);
}

VideoFrameReleaseHelper::~VideoFrameReleaseHelper() = default;

void VideoFrameReleaseHelper::setVsyncSampler(std::shared_ptr<VsyncSampler> sampler) {
  mImpl->sampler = std::move(sampler);
}

void VideoFrameReleaseHelper::onStarted() {
  mImpl->resetAdjustment();
}

void VideoFrameReleaseHelper::onStopped() {
  mImpl->resetAdjustment();
}

void VideoFrameReleaseHelper::onPositionReset() {
  mImpl->resetAdjustment();
}

void VideoFrameReleaseHelper::setPlaybackSpeed(const float playbackSpeed) {
  mImpl->playbackSpeed = playbackSpeed > 0.0f ? playbackSpeed : 1.0f;
}

int64_t VideoFrameReleaseHelper::adjustReleaseTime(const int64_t releaseTimeNs,
        const int64_t presentationTimeUs, const int64_t frameDurationNs,
        const int64_t frameIndex) {
  mImpl->commitPendingFrame(presentationTimeUs);

  int64_t adjustedReleaseTimeNs = releaseTimeNs;

  if (mImpl->lastAdjustedFrameIndex != kIndexUnset && frameIndex != kIndexUnset) {
    int64_t elapsedReleaseTimeSinceLastFrameNs = 0;
    if (frameDurationNs != kTimeUnset) {
      elapsedReleaseTimeSinceLastFrameNs = static_cast<int64_t>(
              (static_cast<double>(frameDurationNs) *
                      static_cast<double>(frameIndex - mImpl->lastAdjustedFrameIndex)) /
              static_cast<double>(mImpl->playbackSpeed));
    } else if (mImpl->lastAdjustedPresentationTimeUs != kTimeUnset) {
      elapsedReleaseTimeSinceLastFrameNs = static_cast<int64_t>(
              (static_cast<double>(presentationTimeUs -
                       mImpl->lastAdjustedPresentationTimeUs) *
                      1000.0) /
              static_cast<double>(mImpl->playbackSpeed));
    }

    const int64_t candidateAdjustedReleaseTimeNs =
            mImpl->lastAdjustedReleaseTimeNs + elapsedReleaseTimeSinceLastFrameNs;
    if (absoluteDifference(releaseTimeNs, candidateAdjustedReleaseTimeNs) <=
            kMaxAdjustmentNs) {
      adjustedReleaseTimeNs = candidateAdjustedReleaseTimeNs;
    } else {
      mImpl->resetAdjustment();
    }
  }

  mImpl->pendingLastAdjustedFrameIndex = frameIndex;
  mImpl->pendingLastAdjustedReleaseTimeNs = adjustedReleaseTimeNs;
  mImpl->pendingLastPresentationTimeUs = presentationTimeUs;

  if (mImpl->sampler == nullptr) {
    return adjustedReleaseTimeNs;
  }

  int64_t sampledVsyncTimeNs = 0;
  int64_t vsyncDurationNs = 0;
  if (!mImpl->sampler->sample(sampledVsyncTimeNs, vsyncDurationNs) ||
      vsyncDurationNs <= 0) {
    return adjustedReleaseTimeNs;
  }

  const int64_t snappedTimeNs = mImpl->findClosestVsyncAndUpdateHysteresis(
          adjustedReleaseTimeNs, sampledVsyncTimeNs, vsyncDurationNs);
  return snappedTimeNs - (vsyncDurationNs * kVsyncOffsetPercentage) / 100;
}

} // namespace coral
