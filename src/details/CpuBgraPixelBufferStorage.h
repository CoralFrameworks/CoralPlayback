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

#ifndef CORAL_PLAYBACK_DETAILS_CPU_BGRA_PIXEL_BUFFER_STORAGE_H
#define CORAL_PLAYBACK_DETAILS_CPU_BGRA_PIXEL_BUFFER_STORAGE_H

#include <coral/media/PixelBufferHandle.h>

#include <cstdint>
#include <utility>
#include <vector>

namespace coral {

/**
 * A top-down CPU BGRA frame that owns its pixels and exposes the PixelBufferStorage contract.
 *
 * <p>Shared by the thumbnail providers that decode into system memory (the Media Foundation source
 * reader and the FFmpeg fallback) so both hand the host the same CPU layout.
 */
class CpuBgraPixelBufferStorage final : public PixelBufferStorage {
public:
  CpuBgraPixelBufferStorage(const uint32_t width, const uint32_t height,
                            std::vector<uint8_t> pixels, const int64_t timeUs,
                            const int rotationDegrees = 0)
      : mPixels(std::move(pixels)) {
    mInfo.width = static_cast<int>(width);
    mInfo.height = static_cast<int>(height);
    mInfo.format = PixelFormat::kFormatBGRA;
    mInfo.storage = PixelBufferStorageType::Cpu;
    mInfo.capabilities = PixelBufferStorageCapability::CpuRead |
                         PixelBufferStorageCapability::CpuWrite;
    mInfo.timeUs = timeUs;
    mInfo.rotationDegrees = rotationDegrees;
    mColor.colorSpace = ColorInfo::SpaceType::kSpaceBT709;
    mColor.colorRange = ColorInfo::RangeType::kRangeLimited;
    mColor.colorTransfer = ColorInfo::TransferType::kTransferSDR;
    mInfo.color = mColor;
  }

  const PixelBufferInfo& info() const override {
    return mInfo;
  }

  bool lock(const PixelBufferLockMode mode, PixelBufferPlane* planes,
            uint32_t* planeCount) override {
    static_cast<void>(mode);
    if (planes == nullptr || planeCount == nullptr || mPixels.empty()) {
      return false;
    }
    planes[0].data = mPixels.data();
    planes[0].rowBytes = mInfo.width * 4;
    planes[0].width = mInfo.width;
    planes[0].height = mInfo.height;
    *planeCount = 1;
    return true;
  }

  void unlock() override {
  }

  void release() override {
  }

private:
  std::vector<uint8_t> mPixels;
  PixelBufferInfo mInfo;
  ColorInfo mColor;
};

} // namespace coral

#endif // CORAL_PLAYBACK_DETAILS_CPU_BGRA_PIXEL_BUFFER_STORAGE_H
