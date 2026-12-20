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

#include "details/VideoFrameConverter.h"

#include <coral/media/PixelBuffer.h>
#include <coral/media/PixelBufferCpu.h>
#include <coral/media/PixelBufferLockGuard.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>

namespace coral {
namespace {

TEST(VideoFrameConverterTest, ConvertsI420WithoutACopy) {
  auto frame = PixelBuffer::createCpu(PixelFormat::kFormatI420, 4, 4);
  ASSERT_NE(frame, nullptr);
  PixelBufferPlane planes[4] = {};
  uint32_t planeCount = 0;
  PixelBufferLockGuard lock(frame);
  ASSERT_TRUE(lock.lock(PixelBufferLockMode::ReadWrite, planes, &planeCount));
  ASSERT_EQ(planeCount, 3u);
  std::memset(planes[0].data, 16, static_cast<size_t>(planes[0].rowBytes) * 4);
  std::memset(planes[1].data, 128, static_cast<size_t>(planes[1].rowBytes) * 2);
  std::memset(planes[2].data, 128, static_cast<size_t>(planes[2].rowBytes) * 2);
  frame->setTimeUs(1234567);

  VideoFrameConverter converter;
  VideoFrameDesc desc;
  ASSERT_TRUE(converter.convertLocked(frame, planes, planeCount, &desc));
  EXPECT_EQ(desc.width, 4u);
  EXPECT_EQ(desc.height, 4u);
  EXPECT_EQ(desc.format, EffectPixelFormat::YUV420);
  EXPECT_EQ(desc.planeCount, 3u);
  EXPECT_EQ(desc.planes[0].data, planes[0].data);
  EXPECT_EQ(desc.planes[1].data, planes[1].data);
  EXPECT_EQ(desc.planes[2].data, planes[2].data);
  EXPECT_EQ(desc.timestamp.value, 1234567);
  EXPECT_EQ(desc.timestamp.timescale, 1'000'000u);
}

TEST(VideoFrameConverterTest, ConvertsNv12IntoI420Scratch) {
  auto frame = PixelBuffer::createCpu(PixelFormat::kFormatNV12, 4, 4);
  ASSERT_NE(frame, nullptr);
  PixelBufferPlane planes[4] = {};
  uint32_t planeCount = 0;
  PixelBufferLockGuard lock(frame);
  ASSERT_TRUE(lock.lock(PixelBufferLockMode::ReadWrite, planes, &planeCount));
  ASSERT_EQ(planeCount, 2u);
  std::memset(planes[0].data, 16, static_cast<size_t>(planes[0].rowBytes) * 4);
  std::memset(planes[1].data, 128, static_cast<size_t>(planes[1].rowBytes) * 2);

  VideoFrameConverter converter;
  VideoFrameDesc desc;
  ASSERT_TRUE(converter.convertLocked(frame, planes, planeCount, &desc));
  EXPECT_EQ(desc.planeCount, 3u);
  ASSERT_NE(desc.planes[0].data, nullptr);
  ASSERT_NE(desc.planes[1].data, nullptr);
  ASSERT_NE(desc.planes[2].data, nullptr);
  EXPECT_EQ(desc.planes[0].rowBytes, 4u);
}

TEST(VideoFrameConverterTest, CropsNv12ToTheDisplaySize) {
  // A 1080-wide stream decodes into 1088 columns. The converter must report the container's 1080 as the
  // picture width while keeping the coded row pitch for addressing, or the padding becomes a green strip.
  auto frame = PixelBuffer::createCpu(PixelFormat::kFormatNV12, 16, 4);
  ASSERT_NE(frame, nullptr);
  PixelBufferPlane planes[4] = {};
  uint32_t planeCount = 0;
  PixelBufferLockGuard lock(frame);
  ASSERT_TRUE(lock.lock(PixelBufferLockMode::ReadWrite, planes, &planeCount));
  std::memset(planes[0].data, 16, static_cast<size_t>(planes[0].rowBytes) * 4);
  std::memset(planes[1].data, 128, static_cast<size_t>(planes[1].rowBytes) * 2);

  VideoFrameConverter converter;
  VideoFrameDesc desc;
  ASSERT_TRUE(converter.convertLocked(frame, planes, planeCount, &desc, 12, 4));
  EXPECT_EQ(desc.width, 12u) << "the visible width, not the coded 16";
  EXPECT_EQ(desc.height, 4u);
  EXPECT_EQ(desc.planes[0].rowBytes, 12u) << "the scratch I420 is allocated at the visible width";
  EXPECT_EQ(desc.planes[1].rowBytes, 6u);
}

TEST(VideoFrameConverterTest, CropsI420ToTheDisplaySizeWithoutCopying) {
  auto frame = PixelBuffer::createCpu(PixelFormat::kFormatI420, 16, 4);
  ASSERT_NE(frame, nullptr);
  PixelBufferPlane planes[4] = {};
  uint32_t planeCount = 0;
  PixelBufferLockGuard lock(frame);
  ASSERT_TRUE(lock.lock(PixelBufferLockMode::ReadWrite, planes, &planeCount));
  ASSERT_EQ(planeCount, 3u);
  std::memset(planes[0].data, 16, static_cast<size_t>(planes[0].rowBytes) * 4);
  std::memset(planes[1].data, 128, static_cast<size_t>(planes[1].rowBytes) * 2);
  std::memset(planes[2].data, 128, static_cast<size_t>(planes[2].rowBytes) * 2);

  VideoFrameConverter converter;
  VideoFrameDesc desc;
  ASSERT_TRUE(converter.convertLocked(frame, planes, planeCount, &desc, 12, 4));
  EXPECT_EQ(desc.width, 12u);
  EXPECT_EQ(desc.height, 4u);
  EXPECT_EQ(desc.planes[0].data, planes[0].data) << "I420 is passed through, not converted";
  EXPECT_EQ(desc.planes[0].rowBytes, 16u) << "the coded stride still addresses the rows";
}

TEST(VideoFrameConverterTest, ConvertsP010IntoThreeSixteenBitPlanes) {
  auto frame = PixelBuffer::createCpu(PixelFormat::kFormatP010, 4, 4);
  ASSERT_NE(frame, nullptr);
  PixelBufferPlane planes[4] = {};
  uint32_t planeCount = 0;
  PixelBufferLockGuard lock(frame);
  ASSERT_TRUE(lock.lock(PixelBufferLockMode::ReadWrite, planes, &planeCount));
  ASSERT_EQ(planeCount, 2u);
  std::memset(planes[0].data, 0, static_cast<size_t>(planes[0].rowBytes) * 4);
  std::memset(planes[1].data, 0x80, static_cast<size_t>(planes[1].rowBytes) * 2);

  VideoFrameConverter converter;
  VideoFrameDesc desc;
  ASSERT_TRUE(converter.convertLocked(frame, planes, planeCount, &desc));
  EXPECT_EQ(desc.format, EffectPixelFormat::YUV420);
  EXPECT_TRUE(desc.p010);
  EXPECT_EQ(desc.planeCount, 3u);
  EXPECT_EQ(desc.planes[0].rowBytes, 8u);
  EXPECT_EQ(desc.planes[1].rowBytes, 4u);
  EXPECT_EQ(desc.planes[2].rowBytes, 4u);
}

TEST(VideoFrameConverterTest, ConvenienceConvertLocksAndUnlocks) {
  auto frame = PixelBuffer::createCpu(PixelFormat::kFormatBGRA, 4, 4);
  ASSERT_NE(frame, nullptr);
  {
    PixelBufferPlane planes[4] = {};
    uint32_t planeCount = 0;
    PixelBufferLockGuard lock(frame);
    ASSERT_TRUE(lock.lock(PixelBufferLockMode::Write, planes, &planeCount));
    ASSERT_EQ(planeCount, 1u);
    std::memset(planes[0].data, 0x40, static_cast<size_t>(planes[0].rowBytes) * 4);
  }

  VideoFrameConverter converter;
  VideoFrameDesc desc;
  ASSERT_TRUE(converter.convert(frame, &desc));
  EXPECT_EQ(desc.format, EffectPixelFormat::BGRA8);
  EXPECT_EQ(desc.planeCount, 1u);
  EXPECT_NE(desc.planes[0].data, nullptr);

  // The convenience wrapper released its read lock, so another lock must succeed afterwards.
  PixelBufferPlane planes[4] = {};
  uint32_t planeCount = 0;
  PixelBufferLockGuard lock(frame);
  EXPECT_TRUE(lock.lock(PixelBufferLockMode::Read, planes, &planeCount));
}

TEST(VideoFrameConverterTest, RejectsNullAndEmptyBuffers) {
  VideoFrameConverter converter;
  VideoFrameDesc desc;
  EXPECT_FALSE(converter.convert(nullptr, &desc));
  EXPECT_FALSE(converter.convert(nullptr, nullptr));
  auto frame = PixelBuffer::createCpu(PixelFormat::kFormatI420, 4, 4);
  ASSERT_NE(frame, nullptr);
  EXPECT_FALSE(converter.convert(frame, nullptr));
}

} // namespace
} // namespace coral
