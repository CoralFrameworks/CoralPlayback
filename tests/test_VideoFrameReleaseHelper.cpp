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

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>

namespace coral {
namespace {

class FakeVsyncSampler final : public VsyncSampler {
 public:
  bool sample(int64_t& vsyncTimeNs, int64_t& vsyncDurationNs) override {
    vsyncTimeNs = timeNs;
    vsyncDurationNs = durationNs;
    return valid;
  }

  bool valid = true;
  int64_t timeNs = 0;
  int64_t durationNs = 16'666'666;
};

TEST(VideoFrameReleaseHelperTest, FirstFrameWithoutVsyncKeepsItsReleaseTime) {
  VideoFrameReleaseHelper helper;
  EXPECT_EQ(helper.adjustReleaseTime(1'000'000'000, 0, 40'000'000, 0),
          1'000'000'000);
}

TEST(VideoFrameReleaseHelperTest, SnapsToTheClosestVsyncAndOffsetsTheRelease) {
  auto sampler = std::make_shared<FakeVsyncSampler>();
  sampler->timeNs = 1'000'000'000;
  sampler->durationNs = 16'666'666;

  VideoFrameReleaseHelper helper(sampler);
  // Five milliseconds after the sampled VSync: the closest VSync is the sampled one, and the
  // release is placed 80% of a refresh interval before it.
  const int64_t adjusted =
          helper.adjustReleaseTime(1'005'000'000, 0, 40'000'000, 0);
  EXPECT_EQ(adjusted, 1'000'000'000 - (16'666'666 * 80) / 100);
}

TEST(VideoFrameReleaseHelperTest, SmoothsTheNextReleaseByTheFrameDuration) {
  auto sampler = std::make_shared<FakeVsyncSampler>();
  sampler->valid = false;

  VideoFrameReleaseHelper helper(sampler);
  EXPECT_EQ(helper.adjustReleaseTime(1'000'000'000, 0, 40'000'000, 0),
          1'000'000'000);

  // The unadjusted time has 5 ms of jitter; the helper keeps the frame cadence instead.
  EXPECT_EQ(helper.adjustReleaseTime(1'045'000'000, 40'000, 40'000'000, 1),
          1'040'000'000);
}

TEST(VideoFrameReleaseHelperTest, ResetsWhenTheCandidateDriftsFartherThan20ms) {
  auto sampler = std::make_shared<FakeVsyncSampler>();
  sampler->valid = false;

  VideoFrameReleaseHelper helper(sampler);
  EXPECT_EQ(helper.adjustReleaseTime(1'000'000'000, 0, 40'000'000, 0),
          1'000'000'000);

  // The candidate is 1.04 s but the unadjusted time is 1.065 s: 25 ms away, so the smoothing
  // history is discarded and the raw release is kept.
  EXPECT_EQ(helper.adjustReleaseTime(1'065'000'000, 40'000, 40'000'000, 1),
          1'065'000'000);
}

TEST(VideoFrameReleaseHelperTest, Keeps25FpsHoldsToTwoOrThreeRefreshIntervals) {
  auto sampler = std::make_shared<FakeVsyncSampler>();
  sampler->timeNs = 0;
  sampler->durationNs = 16'666'666;

  VideoFrameReleaseHelper helper(sampler);
  int64_t lastSlot = -1;
  int countTwo = 0;
  int countThree = 0;

  for (int64_t i = 0; i < 25; ++i) {
    const int64_t releaseNs = i * 40'000'000;
    const int64_t adjusted = helper.adjustReleaseTime(
            releaseNs, i * 40'000, 40'000'000, i);
    // The helper releases 80% of a refresh before the target VSync; recover the slot.
    const int64_t targetVsync =
            adjusted + (sampler->durationNs * 80) / 100;
    const int64_t slot = static_cast<int64_t>(
            std::llround(static_cast<double>(targetVsync) /
                    static_cast<double>(sampler->durationNs)));
    if (lastSlot >= 0) {
      const int64_t hold = slot - lastSlot;
      EXPECT_GE(hold, 2);
      EXPECT_LE(hold, 3);
      countTwo += hold == 2 ? 1 : 0;
      countThree += hold == 3 ? 1 : 0;
    }
    lastSlot = slot;
  }

  // 25 frames over 60 slots average 2.4 refreshes: both 2 and 3 must appear, and the helper must
  // not produce a 1 or 4 interval.
  EXPECT_GT(countTwo, 0);
  EXPECT_GT(countThree, 0);
}

} // namespace
} // namespace coral
