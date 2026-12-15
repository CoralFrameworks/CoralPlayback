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

#include "details/SeekRequestCoalescer.h"

#include <gtest/gtest.h>

#include <atomic>
#include <thread>

namespace coral {
namespace {

TEST(SeekRequestCoalescerTest, KeepsOnlyTheNewestTarget) {
  SeekRequestCoalescer requests;

  EXPECT_TRUE(requests.request(1'000'000));
  // A target that arrives while one is pending replaces it without asking for another message.
  EXPECT_FALSE(requests.request(2'000'000));
  EXPECT_FALSE(requests.request(3'000'000));

  int64_t target = 0;
  ASSERT_TRUE(requests.take(target));
  EXPECT_EQ(target, 3'000'000);
  EXPECT_EQ(requests.requestedCount(), 3u);
  EXPECT_EQ(requests.appliedCount(), 1u);

  // The slot is empty again, so the next target has to post a new message.
  EXPECT_FALSE(requests.take(target));
  EXPECT_TRUE(requests.request(4'000'000));
  ASSERT_TRUE(requests.take(target));
  EXPECT_EQ(target, 4'000'000);
}

TEST(SeekRequestCoalescerTest, ARequestDuringAnAppliedSeekBecomesTheNextPendingRequest) {
  SeekRequestCoalescer requests;
  ASSERT_TRUE(requests.request(1'000'000));

  int64_t first = 0;
  ASSERT_TRUE(requests.take(first));
  EXPECT_EQ(first, 1'000'000);

  // The playback thread is now applying the seek; a new pointer position must not be lost.
  EXPECT_TRUE(requests.request(2'000'000));
  int64_t second = 0;
  ASSERT_TRUE(requests.take(second));
  EXPECT_EQ(second, 2'000'000);
}

TEST(SeekRequestCoalescerTest, ConcurrentRequestsNeverLoseTheNewestTarget) {
  SeekRequestCoalescer requests;
  std::atomic<bool> requested{false};
  std::atomic<bool> taken{false};
  std::thread producer([&] {
    (void) requests.request(1'000'000);
    requested.store(true, std::memory_order_release);
    while (!taken.load(std::memory_order_acquire)) {
      std::this_thread::yield();
    }
    // Arrives while the playback thread is applying the first target: it must be kept, not lost.
    (void) requests.request(2'000'000);
  });

  while (!requested.load(std::memory_order_acquire)) {
    std::this_thread::yield();
  }
  int64_t first = 0;
  ASSERT_TRUE(requests.take(first));
  EXPECT_EQ(first, 1'000'000);
  taken.store(true, std::memory_order_release);
  producer.join();

  int64_t second = 0;
  ASSERT_TRUE(requests.take(second));
  EXPECT_EQ(second, 2'000'000);
}

} // namespace
} // namespace coral
