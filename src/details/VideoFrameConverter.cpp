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

#include "VideoFrameConverter.h"

#include <coral/media/ColorInfo.h>
#include <coral/media/PixelBuffer.h>
#include <coral/media/PixelBufferLockGuard.h>

#include <libyuv/convert.h>

#include <algorithm>
#include <limits>
#include <new>
#include <utility>

namespace coral {
namespace {

void applyColorInfo(const PixelBufferInfo& info, VideoFrameDesc* frame) {
  const ColorInfo& color = info.color;
  frame->bt709 = color.colorSpace == ColorInfo::SpaceType::kSpaceBT709;
  frame->fullRange = color.colorRange == ColorInfo::RangeType::kRangeFull;
  frame->bt2020 = color.colorSpace == ColorInfo::SpaceType::kSpaceBT2020;
  frame->hdr = frame->bt2020 &&
               (color.colorTransfer == ColorInfo::TransferType::kTransferST2084 ||
                color.colorTransfer == ColorInfo::TransferType::kTransferHLG);
  frame->hdrTransfer = color.colorTransfer == ColorInfo::TransferType::kTransferHLG
                           ? EffectHdrTransfer::HLG
                           : EffectHdrTransfer::PQ;
}

} // namespace anonymous

VideoFrameConverter::VideoFrameConverter() = default;

VideoFrameConverter::~VideoFrameConverter() = default;

bool VideoFrameConverter::convertLocked(const std::shared_ptr<PixelBuffer>& buffer,
                                        const PixelBufferPlane* planes, const uint32_t planeCount,
                                        VideoFrameDesc* frame, const int displayWidth,
                                        const int displayHeight) {
  if (buffer == nullptr || planes == nullptr || frame == nullptr) {
    return false;
  }

  const PixelBufferInfo& info = buffer->info();
  const int bufferWidth = info.width;
  const int bufferHeight = info.height;
  const int width = displayWidth > 0 ? std::min(displayWidth, bufferWidth) : bufferWidth;
  const int height = displayHeight > 0 ? std::min(displayHeight, bufferHeight) : bufferHeight;
  if (width <= 0 || height <= 0) {
    return false;
  }

  *frame = VideoFrameDesc{};
  frame->width = static_cast<uint32_t>(width);
  frame->height = static_cast<uint32_t>(height);
  frame->colorSpace = EffectColorSpace::SRGB;
  frame->source = EffectFrameSource::Planes;
  frame->timestamp = RenderTime::fromTicks(info.timeUs, 1'000'000);
  applyColorInfo(info, frame);

  switch (info.format) {
    case PixelFormat::kFormatI420: {
      if (planeCount < 3 || planes[0].data == nullptr || planes[1].data == nullptr ||
          planes[2].data == nullptr) {
        return false;
      }
      const int chromaWidth = (width + 1) / 2;
      if (static_cast<int64_t>(planes[0].rowBytes) < width ||
          static_cast<int64_t>(planes[1].rowBytes) < chromaWidth ||
          static_cast<int64_t>(planes[2].rowBytes) < chromaWidth || planes[0].height < height ||
          planes[1].height < (height + 1) / 2 || planes[2].height < (height + 1) / 2) {
        return false;
      }
      frame->format = EffectPixelFormat::YUV420;
      frame->planeCount = 3;
      frame->planes[0] = { planes[0].data, static_cast<uint32_t>(planes[0].rowBytes) };
      frame->planes[1] = { planes[1].data, static_cast<uint32_t>(planes[1].rowBytes) };
      frame->planes[2] = { planes[2].data, static_cast<uint32_t>(planes[2].rowBytes) };
      return true;
    }

    case PixelFormat::kFormatNV12: {
      if (planeCount < 2 || planes[0].data == nullptr || planes[1].data == nullptr) {
        return false;
      }
      const int chromaWidth = (width + 1) / 2;
      const int chromaHeight = (height + 1) / 2;
      if (static_cast<int64_t>(planes[0].rowBytes) < width ||
          static_cast<int64_t>(planes[1].rowBytes) < static_cast<int64_t>(chromaWidth) * 2 ||
          planes[0].height < height || planes[1].height < chromaHeight) {
        return false;
      }
      // The scratch I420 is sized to the visible rectangle; the source pitch stays the coded one, so
      // libyuv crops the decoder's right/bottom padding instead of converting it into the picture.
      const size_t lumaBytes = static_cast<size_t>(width) * static_cast<size_t>(height);
      const size_t chromaBytes = static_cast<size_t>(chromaWidth) *
                                 static_cast<size_t>(chromaHeight);
      try {
        mNv12ToI420.resize(lumaBytes + chromaBytes * 2);
      } catch (const std::bad_alloc&) {
        return false;
      }
      uint8_t* const y = mNv12ToI420.data();
      uint8_t* const u = y + lumaBytes;
      uint8_t* const v = u + chromaBytes;
      if (libyuv::NV12ToI420(planes[0].data, planes[0].rowBytes, planes[1].data,
                             planes[1].rowBytes, y, width, u, chromaWidth, v, chromaWidth, width,
                             height) != 0) {
        return false;
      }
      frame->format = EffectPixelFormat::YUV420;
      frame->planeCount = 3;
      frame->planes[0] = { y, static_cast<uint32_t>(width) };
      frame->planes[1] = { u, static_cast<uint32_t>(chromaWidth) };
      frame->planes[2] = { v, static_cast<uint32_t>(chromaWidth) };
      return true;
    }

    case PixelFormat::kFormatP010: {
      if (planeCount < 2 || planes[0].data == nullptr || planes[1].data == nullptr) {
        return false;
      }
      const int chromaWidth = (width + 1) / 2;
      const int chromaHeight = (height + 1) / 2;
      if (static_cast<int64_t>(planes[0].rowBytes) < static_cast<int64_t>(width) * 2 ||
          static_cast<int64_t>(planes[1].rowBytes) < static_cast<int64_t>(chromaWidth) * 4 ||
          planes[0].rowBytes % 2 != 0 || planes[1].rowBytes % 2 != 0 ||
          planes[0].height < height || planes[1].height < chromaHeight) {
        return false;
      }
      // P010 is a bi-planar layout with 16-bit words. The CPU effect input expects three planar
      // 16-bit planes (I010), so deinterleave the chroma into a scratch buffer at the visible size.
      const size_t lumaSamples = static_cast<size_t>(width) * static_cast<size_t>(height);
      const size_t chromaSamples = static_cast<size_t>(chromaWidth) *
                                   static_cast<size_t>(chromaHeight);
      if (lumaSamples > std::numeric_limits<size_t>::max() - chromaSamples * 2) {
        return false;
      }
      const size_t totalSamples = lumaSamples + chromaSamples * 2;
      try {
        mP010ToI010.resize(totalSamples);
      } catch (const std::bad_alloc&) {
        return false;
      }
      uint16_t* const y = mP010ToI010.data();
      uint16_t* const u = y + lumaSamples;
      uint16_t* const v = u + chromaSamples;
      if (libyuv::P010ToI010(reinterpret_cast<const uint16_t*>(planes[0].data),
                             planes[0].rowBytes / 2,
                             reinterpret_cast<const uint16_t*>(planes[1].data),
                             planes[1].rowBytes / 2, y, width, u, chromaWidth, v, chromaWidth,
                             width, height) != 0) {
        return false;
      }
      frame->format = EffectPixelFormat::YUV420;
      frame->p010 = true;
      frame->planeCount = 3;
      frame->planes[0] = { reinterpret_cast<const uint8_t*>(y),
                           static_cast<uint32_t>(width * 2) };
      frame->planes[1] = { reinterpret_cast<const uint8_t*>(u),
                           static_cast<uint32_t>(chromaWidth * 2) };
      frame->planes[2] = { reinterpret_cast<const uint8_t*>(v),
                           static_cast<uint32_t>(chromaWidth * 2) };
      return true;
    }

    case PixelFormat::kFormatBGRA:
    case PixelFormat::kFormatRGBA: {
      if (planeCount < 1 || planes[0].data == nullptr ||
          static_cast<int64_t>(planes[0].rowBytes) < static_cast<int64_t>(width) * 4 ||
          planes[0].height < height) {
        return false;
      }
      frame->format = info.format == PixelFormat::kFormatBGRA
                        ? EffectPixelFormat::BGRA8
                        : EffectPixelFormat::RGBA8;
      frame->planeCount = 1;
      frame->planes[0] = { planes[0].data, static_cast<uint32_t>(planes[0].rowBytes) };
      return true;
    }

    default:
      // Surface formats have no CPU mapping; a caller must use its platform sink for those.
      return false;
  }
}

bool VideoFrameConverter::convert(const std::shared_ptr<PixelBuffer>& buffer,
                                  VideoFrameDesc* frame, const int displayWidth,
                                  const int displayHeight) {
  if (buffer == nullptr || frame == nullptr) {
    return false;
  }
  PixelBufferPlane planes[4] = {};
  uint32_t planeCount = 0;
  PixelBufferLockGuard lock(buffer);
  if (!lock.lock(PixelBufferLockMode::Read, planes, &planeCount)) {
    return false;
  }
  return convertLocked(buffer, planes, planeCount, frame, displayWidth, displayHeight);
}

} // namespace coral
