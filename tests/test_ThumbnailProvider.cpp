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

#include <coral/playback/FallbackThumbnailProvider.h>
#include <coral/playback/FfmpegThumbnailProvider.h>
#include <coral/playback/LivePlayer.h>
#include <coral/playback/NullThumbnailProvider.h>
#include <coral/playback/Thumbnail.h>
#include <coral/playback/ThumbnailCache.h>

#include <coral/media/PixelBuffer.h>

#include <gtest/gtest.h>

#include "TestAssets.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <future>
#include <memory>
#include <string>

namespace coral {
namespace {

std::shared_ptr<PixelBuffer> makeFrame() {
  auto pixels = std::make_shared<I420PixelBuffer>(4, 4);
  return PixelBuffer::fromAVPixelBuffer(pixels);
}

class FakeThumbnailProvider final : public ThumbnailProvider {
public:
  void requestThumbnail(const int64_t positionUs, Callback callback) override {
    requests.fetch_add(1, std::memory_order_acq_rel);
    requested.store(positionUs, std::memory_order_release);
    if (callback) {
      Thumbnail thumbnail;
      thumbnail.positionUs = positionUs;
      callback(std::move(thumbnail));
    }
  }

  void prefetch(const int64_t positionUs) override {
    prefetched.store(positionUs, std::memory_order_release);
    prefetchCount.fetch_add(1, std::memory_order_acq_rel);
  }

  void cancelPrefetch() override {
    prefetchCancelled.fetch_add(1, std::memory_order_acq_rel);
  }

  void cancel() override {
    cancelled.fetch_add(1, std::memory_order_acq_rel);
  }

  std::atomic<int64_t> requested{0};
  std::atomic<int64_t> prefetched{0};
  std::atomic<int> requests{0};
  std::atomic<int> prefetchCount{0};
  std::atomic<int> prefetchCancelled{0};
  std::atomic<int> cancelled{0};
};

/** A provider that produces a frame, used as the fallback in the fallback tests. */
class FrameThumbnailProvider final : public ThumbnailProvider {
public:
  explicit FrameThumbnailProvider(std::shared_ptr<PixelBuffer> frame) : mFrame(std::move(frame)) {
  }

  void requestThumbnail(const int64_t positionUs, Callback callback) override {
    requests.fetch_add(1, std::memory_order_acq_rel);
    if (callback) {
      Thumbnail thumbnail;
      thumbnail.positionUs = positionUs;
      thumbnail.frame = mFrame;
      callback(std::move(thumbnail));
    }
  }

  std::atomic<int> requests{0};

private:
  std::shared_ptr<PixelBuffer> mFrame;
};

TEST(ThumbnailProviderTest, ForwardsRequestsAndCancelsOnRelease) {
  // The provider is a fake, so this case only checks the player's forwarding and needs no media
  // fixture.
  auto player = LivePlayer::create("video.mp4");
  ASSERT_NE(player, nullptr);

  // A plain provider is installed behind the caching decorator.
  auto plain = std::make_shared<FakeThumbnailProvider>();
  player->setThumbnailProvider(plain);
  ASSERT_NE(player->getThumbnailProvider(), nullptr);
  EXPECT_NE(player->getThumbnailProvider(), plain);
  EXPECT_NE(std::dynamic_pointer_cast<CachingThumbnailProvider>(player->getThumbnailProvider()),
            nullptr);

  // A pass-through cache keeps the request positions unchanged while the player forwards them.
  auto provider = std::make_shared<FakeThumbnailProvider>();
  ThumbnailCacheConfig config;
  config.capacity = 0;
  config.bucketUs = 1;
  config.prefetchBefore = 0;
  config.prefetchAfter = 0;
  auto cache = CachingThumbnailProvider::create(provider, config);
  ASSERT_NE(cache, nullptr);
  player->setThumbnailProvider(cache);
  EXPECT_EQ(player->getThumbnailProvider(), cache);

  int64_t receivedUs = -1;
  player->requestThumbnail(1'500'000, [&](Thumbnail thumbnail) {
    receivedUs = thumbnail.positionUs;
  });
  EXPECT_EQ(provider->requested.load(std::memory_order_acquire), 1'500'000);
  EXPECT_EQ(receivedUs, 1'500'000);
  EXPECT_EQ(provider->requests.load(std::memory_order_acquire), 1);

  player->prefetchThumbnail(2'500'000);
  EXPECT_EQ(provider->requested.load(std::memory_order_acquire), 2'500'000);
  EXPECT_EQ(provider->requests.load(std::memory_order_acquire), 2);

  player->prefetchThumbnails(0, 5'000'000, 1'000'000);
  EXPECT_EQ(provider->requests.load(std::memory_order_acquire), 7);

  player->cancelThumbnailPrefetch();

  player->release();
  EXPECT_GE(provider->cancelled.load(std::memory_order_acquire), 1);
}

TEST(ThumbnailProviderTest, RejectsInvalidArguments) {
  EXPECT_EQ(ThumbnailProvider::create(""), nullptr);
  EXPECT_EQ(ThumbnailProvider::create("video.mp4", 0, 90), nullptr);
  EXPECT_EQ(ThumbnailProvider::create("video.mp4", 320, 0), nullptr);
}

TEST(ThumbnailProviderTest, CreatesAProviderForTheFixture) {
  const std::string path = std::string(CORAL_ASSETS_DIR) + "/video/video720p_5s.mp4";
  if (!std::filesystem::exists(path)) {
    GTEST_SKIP() << coral::test::testAssetMissing(path);
  }
  auto provider = ThumbnailProvider::create(path, 160, 90);
  ASSERT_NE(provider, nullptr);

  auto promise = std::make_shared<std::promise<Thumbnail>>();
  auto future = promise->get_future();
  provider->requestThumbnail(1'000'000, [promise](Thumbnail thumbnail) {
    promise->set_value(std::move(thumbnail));
  });
  ASSERT_EQ(future.wait_for(std::chrono::seconds(10)), std::future_status::ready);
  const auto thumbnail = future.get();
  EXPECT_EQ(thumbnail.positionUs, 1'000'000);

#if defined(_WIN32) || defined(__APPLE__)
  // Both platform services decode the H.264 MP4 fixture, so the platform provider answers even when
  // the FFmpeg fallback is compiled in.
  ASSERT_NE(thumbnail.frame, nullptr);
#else
  EXPECT_EQ(thumbnail.frame != nullptr, FfmpegThumbnailProvider::isAvailable());
#endif
  if (thumbnail.frame != nullptr) {
    EXPECT_GT(thumbnail.frame->width(), 0);
    EXPECT_GT(thumbnail.frame->height(), 0);
    EXPECT_LE(thumbnail.frame->width(), 160);
    EXPECT_LE(thumbnail.frame->height(), 90);
  }
}

TEST(NullThumbnailProviderTest, CompletesTheRequestWithoutAFrame) {
  auto provider = NullThumbnailProvider::create();
  ASSERT_NE(provider, nullptr);

  int callbacks = 0;
  int64_t positionUs = -1;
  bool hasFrame = true;
  provider->requestThumbnail(700'000, [&](Thumbnail thumbnail) {
    ++callbacks;
    positionUs = thumbnail.positionUs;
    hasFrame = thumbnail.frame != nullptr;
  });
  EXPECT_EQ(callbacks, 1);
  EXPECT_EQ(positionUs, 700'000);
  EXPECT_FALSE(hasFrame);
}

TEST(FallbackThumbnailProviderTest, RequestsTheFallbackWhenThePrimaryHasNoFrame) {
  auto primary = std::make_shared<FakeThumbnailProvider>();
  auto fallback = std::make_shared<FrameThumbnailProvider>(makeFrame());
  auto provider = FallbackThumbnailProvider::create(primary, fallback);
  ASSERT_NE(provider, nullptr);

  Thumbnail received;
  provider->requestThumbnail(1'500'000, [&](Thumbnail thumbnail) {
    received = std::move(thumbnail);
  });
  EXPECT_EQ(primary->requested.load(std::memory_order_acquire), 1'500'000);
  EXPECT_EQ(fallback->requests.load(std::memory_order_acquire), 1);
  ASSERT_NE(received.frame, nullptr);
  EXPECT_EQ(received.positionUs, 1'500'000);
}

TEST(FallbackThumbnailProviderTest, KeepsThePrimaryFrame) {
  auto primary = std::make_shared<FrameThumbnailProvider>(makeFrame());
  auto fallback = std::make_shared<FakeThumbnailProvider>();
  auto provider = FallbackThumbnailProvider::create(primary, fallback);
  ASSERT_NE(provider, nullptr);

  Thumbnail received;
  provider->requestThumbnail(2'000'000, [&](Thumbnail thumbnail) {
    received = std::move(thumbnail);
  });
  EXPECT_EQ(primary->requests.load(std::memory_order_acquire), 1);
  EXPECT_EQ(fallback->requested.load(std::memory_order_acquire), 0);
  ASSERT_NE(received.frame, nullptr);
  EXPECT_EQ(received.positionUs, 2'000'000);
}

TEST(FallbackThumbnailProviderTest, StopsAskingThePrimaryAfterItHasNoFrame) {
  auto primary = std::make_shared<FakeThumbnailProvider>();
  auto fallback = std::make_shared<FrameThumbnailProvider>(makeFrame());
  auto provider = FallbackThumbnailProvider::create(primary, fallback);
  ASSERT_NE(provider, nullptr);

  provider->requestThumbnail(1'000'000, [](Thumbnail) {});
  provider->requestThumbnail(2'000'000, [](Thumbnail) {});
  // The first request detected that the primary cannot read this media; the second went straight to
  // the fallback and did not touch the primary again.
  EXPECT_EQ(primary->requested.load(std::memory_order_acquire), 1'000'000);
  EXPECT_EQ(fallback->requests.load(std::memory_order_acquire), 2);
}

TEST(FallbackThumbnailProviderTest, CollapsesToTheOnlyProvider) {
  auto primary = std::make_shared<FakeThumbnailProvider>();
  auto fallback = std::make_shared<FrameThumbnailProvider>(makeFrame());
  EXPECT_EQ(FallbackThumbnailProvider::create(nullptr, fallback), fallback);
  EXPECT_EQ(FallbackThumbnailProvider::create(primary, nullptr), primary);
  EXPECT_EQ(FallbackThumbnailProvider::create(nullptr, nullptr), nullptr);
}

TEST(FfmpegThumbnailProviderTest, DecodesAFrameAtTheRequestedTime) {
  if (!FfmpegThumbnailProvider::isAvailable()) {
    GTEST_SKIP() << "This build has no FFmpeg fallback";
  }
  const std::string path = std::string(CORAL_ASSETS_DIR) + "/video/video720p_5s.mp4";
  if (!std::filesystem::exists(path)) {
    GTEST_SKIP() << coral::test::testAssetMissing(path);
  }
  auto provider = FfmpegThumbnailProvider::create(path, 160, 90);
  ASSERT_NE(provider, nullptr);

  auto promise = std::make_shared<std::promise<Thumbnail>>();
  auto future = promise->get_future();
  provider->requestThumbnail(1'000'000, [promise](Thumbnail thumbnail) {
    promise->set_value(std::move(thumbnail));
  });
  ASSERT_EQ(future.wait_for(std::chrono::seconds(10)), std::future_status::ready);
  const auto thumbnail = future.get();
  ASSERT_NE(thumbnail.frame, nullptr);
  EXPECT_EQ(thumbnail.positionUs, 1'000'000);
  EXPECT_GT(thumbnail.frame->width(), 0);
  EXPECT_GT(thumbnail.frame->height(), 0);
  EXPECT_LE(thumbnail.frame->width(), 160);
  EXPECT_LE(thumbnail.frame->height(), 90);

  PixelBufferPlane plane;
  uint32_t planeCount = 0;
  ASSERT_TRUE(thumbnail.frame->lock(PixelBufferLockMode::Read, &plane, &planeCount));
  EXPECT_EQ(planeCount, 1u);
  EXPECT_GE(plane.rowBytes, thumbnail.frame->width() * 4);
  thumbnail.frame->unlock();
}

} // namespace
} // namespace coral
