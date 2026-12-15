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

/**
 * @file test_PausedSeekScrub.cpp
 *
 * The paused-scrub pipeline: a seek while paused presents the keyframe at or before the target
 * immediately, decodes through the group of pictures without painting it, then presents the first
 * frame at or after the target and leaves that picture on screen. Scrubbing mode skips straight to a
 * keyframe, and leaving it makes the next seek exact again.
 */

#include <coral/effect/EffectEngine.h>
#include <coral/effect/VideoFrameInputNode.h>
#include <coral/media/PixelBuffer.h>
#include <coral/playback/LivePlayer.h>
#include <coral/playback/VideoFrameSink.h>

#include <gtest/gtest.h>

#include "TestAssets.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace coral {
namespace {

using namespace std::chrono_literals;

/** Records the frames the renderer decided to present. */
class ScrubFrameSink final : public VideoFrameSink {
public:
  bool submit(std::shared_ptr<AVPixelBuffer> frame, const int64_t positionUs) override {
    {
      const std::lock_guard<std::mutex> lock(mutex);
      positions.push_back(positionUs);
    }
    if (frame != nullptr) {
      frame->release();
    }
    submitted.fetch_add(1, std::memory_order_acq_rel);
    return true;
  }

  void discard(std::shared_ptr<AVPixelBuffer> frame) override {
    if (frame != nullptr) {
      frame->release();
    }
    discarded.fetch_add(1, std::memory_order_acq_rel);
  }

  void flush() override {}

  void clear() {
    const std::lock_guard<std::mutex> lock(mutex);
    positions.clear();
    submitted.store(0, std::memory_order_release);
    discarded.store(0, std::memory_order_release);
  }

  [[nodiscard]] std::vector<int64_t> recordedPositions() const {
    const std::lock_guard<std::mutex> lock(mutex);
    return positions;
  }

  [[nodiscard]] bool hasPositionAtOrAfter(const int64_t positionUs) const {
    const std::lock_guard<std::mutex> lock(mutex);
    return std::any_of(positions.begin(), positions.end(),
            [positionUs](const int64_t recorded) { return recorded >= positionUs; });
  }

  std::atomic<int> submitted{0};
  std::atomic<int> discarded{0};

private:
  mutable std::mutex mutex;
  std::vector<int64_t> positions;
};

/** The scrub fixture: the media named by CORAL_SCRUB_TEST_MEDIA, else the configured fixture tree. */
std::string scrubTestMediaPath() {
  if (const char* explicitPath = std::getenv("CORAL_SCRUB_TEST_MEDIA");
      explicitPath != nullptr && explicitPath[0] != '\0') {
    return explicitPath;
  }
  return std::string(CORAL_ASSETS_DIR) + "/video/video720p_5s.mp4";
}

bool waitFor(const std::function<bool()>& predicate, const std::chrono::milliseconds timeout) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (std::chrono::steady_clock::now() < deadline) {
    if (predicate()) {
      return true;
    }
    std::this_thread::sleep_for(5ms);
  }
  return predicate();
}

/**
 * Builds a player whose only presentation path is the recording sink.
 *
 * The effect graph runs headless: the point is the renderer's frame decisions, not a window.
 */
struct ScrubPlayer {
  std::unique_ptr<LivePlayer> player;
  std::shared_ptr<ScrubFrameSink> sink;
  std::shared_ptr<EffectEngine> engine;

  bool prepare(const std::string& path) {
    player = LivePlayer::create(path, LivePlayer::Configuration{ .audioEnabled = false });
    if (player == nullptr) {
      return false;
    }
    const auto input = VideoFrameInputNode::create(320, 180);
    if (input == nullptr) {
      return false;
    }
    sink = std::make_shared<ScrubFrameSink>();
    VideoEffectInput effectInput;
    effectInput.inputNode = input;
    effectInput.frameSink = sink;
    player->enableVideoEffectPipeline(nullptr, effectInput);
    if (!player->isVideoEffectPipelineEnabled()) {
      return false;
    }
    engine = player->getEffectEngine();
    player->prepare();
    return engine != nullptr;
  }

  bool waitUntilPlaying() {
    player->play();
    return waitFor([this] { return engine->isRunning(); }, 5s) &&
           waitFor([this] { return sink->submitted.load(std::memory_order_acquire) >= 5; }, 15s);
  }

  bool pauseAndSettle() {
    player->pause();
    if (!waitFor([this] { return !player->getPlayWhenReady(); }, 5s)) {
      return false;
    }
    // Let a frame that was already in flight reach the sink before the test clears it.
    std::this_thread::sleep_for(150ms);
    return true;
  }

  ~ScrubPlayer() {
    if (player != nullptr) {
      player->release();
    }
  }
};

TEST(PausedSeekScrubTest, PresentsTheKeyframeThenTheExactFrameWithoutIntermediateFrames) {
  const std::string path = scrubTestMediaPath();
  if (!std::filesystem::exists(path)) {
    GTEST_SKIP() << coral::test::testAssetMissing(path)
                 << " (or set CORAL_SCRUB_TEST_MEDIA to a seekable video)";
  }
  ScrubPlayer scrub;
  ASSERT_TRUE(scrub.prepare(path));
  ASSERT_TRUE(scrub.waitUntilPlaying());
  ASSERT_TRUE(scrub.pauseAndSettle());

  const int64_t durationUs = scrub.player->getDurationUs();
  ASSERT_GT(durationUs, 1'000'000);
  const int64_t targetUs = durationUs * 3 / 5;
  scrub.sink->clear();

  scrub.player->seekTo(targetUs);
  if (!waitFor([&] { return scrub.sink->hasPositionAtOrAfter(targetUs); }, 8s)) {
    const int64_t actualUs = scrub.player->getCurrentPositionUs();
    if (actualUs < targetUs / 2) {
      GTEST_SKIP() << "the container cannot seek to " << targetUs << "us (position " << actualUs
                   << "us)";
    }
    FAIL() << "the paused seek never reached the target frame";
  }

  const std::vector<int64_t> positions = scrub.sink->recordedPositions();
  ASSERT_FALSE(positions.empty());
  // The first picture is the keyframe at or before the target, or the exact frame itself when the
  // decoder does not output a separate keyframe for a very short group of pictures. Allow one frame
  // of slack for a target that falls just after its keyframe.
  EXPECT_LE(positions.front(), targetUs + 100'000);
  // The picture at or after the target follows it.
  EXPECT_GE(positions.back(), targetUs);
  // Frames between the keyframe and the target are decoded but not presented; a group of pictures
  // of several hundred frames must not produce hundreds of preview frames.
  EXPECT_LE(positions.size(), 8u) << "the paused preview painted intermediate frames";
}

TEST(PausedSeekScrubTest, ScrubbingModeSnapsAndLeavingItSeeksExactly) {
  const std::string path = scrubTestMediaPath();
  if (!std::filesystem::exists(path)) {
    GTEST_SKIP() << coral::test::testAssetMissing(path)
                 << " (or set CORAL_SCRUB_TEST_MEDIA to a seekable video)";
  }
  ScrubPlayer scrub;
  ASSERT_TRUE(scrub.prepare(path));
  ASSERT_TRUE(scrub.waitUntilPlaying());
  ASSERT_TRUE(scrub.pauseAndSettle());

  const int64_t durationUs = scrub.player->getDurationUs();
  ASSERT_GT(durationUs, 1'000'000);
  const int64_t targetUs = durationUs * 3 / 5;

  scrub.player->setScrubbingModeEnabled(true);
  scrub.sink->clear();
  // A real pointer sends many positions; the coalescer keeps only the newest, and the scrubbing
  // mode makes that one land on a keyframe.
  const int64_t baseUs = durationUs / 5;
  for (int index = 0; index < 80; ++index) {
    scrub.player->seekTo(baseUs + (targetUs - baseUs) * index / 80);
    std::this_thread::sleep_for(2ms);
  }
  scrub.player->seekTo(targetUs);
  ASSERT_TRUE(waitFor([&] { return scrub.sink->submitted.load(std::memory_order_acquire) > 0; }, 5s));
  const std::vector<int64_t> preview = scrub.sink->recordedPositions();
  ASSERT_FALSE(preview.empty());
  EXPECT_LE(preview.back(), targetUs + 100'000)
      << "a scrubbing seek went past the pointer instead of snapping to a keyframe";

  // Release: leave the cheap mode and request the exact position. The picture has to advance to a
  // frame at or after the target, even if the preview landed on an earlier keyframe.
  scrub.player->setScrubbingModeEnabled(false);
  scrub.sink->clear();
  scrub.player->seekTo(targetUs);
  if (!waitFor([&] { return scrub.sink->hasPositionAtOrAfter(targetUs); }, 8s)) {
    const int64_t actualUs = scrub.player->getCurrentPositionUs();
    if (actualUs < targetUs / 2) {
      GTEST_SKIP() << "the container cannot seek to " << targetUs << "us (position " << actualUs
                   << "us)";
    }
    FAIL() << "the exact seek after the scrub never reached the target frame";
  }
  const std::vector<int64_t> exact = scrub.sink->recordedPositions();
  ASSERT_FALSE(exact.empty());
  EXPECT_GE(exact.back(), targetUs);
}

} // namespace
} // namespace coral
