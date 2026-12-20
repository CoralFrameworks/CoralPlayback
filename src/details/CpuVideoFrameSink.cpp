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

#include "CpuVideoFrameSink.h"

#include <coral/media/Format.h>
#include <coral/media/PixelBuffer.h>
#include <coral/media/PixelBufferLockGuard.h>

#include <utility>

namespace coral {

CpuVideoFrameSink::CpuVideoFrameSink(std::shared_ptr<VideoFrameInputNode> input)
    : mInput(std::move(input)) {
}

CpuVideoFrameSink::~CpuVideoFrameSink() = default;

void CpuVideoFrameSink::setInputFormat(const std::shared_ptr<MediaFormat>& format) {
  if (format == nullptr) {
    mDisplayWidth = 0;
    mDisplayHeight = 0;
    return;
  }
  mDisplayWidth = format->getWidth();
  mDisplayHeight = format->getHeight();
}

bool CpuVideoFrameSink::submit(std::shared_ptr<PixelBuffer> frame, int64_t positionUs) {
  static_cast<void>(positionUs);
  if (mInput == nullptr || frame == nullptr) {
    return false;
  }

  PixelBufferPlane planes[4] = {};
  uint32_t planeCount = 0;
  PixelBufferLockGuard lock(frame);
  if (!lock.lock(PixelBufferLockMode::Read, planes, &planeCount)) {
    return false;
  }
  VideoFrameDesc desc;
  if (!mConverter.convertLocked(frame, planes, planeCount, &desc, mDisplayWidth,
                                mDisplayHeight)) {
    return false;
  }
  // The node copies/converts the planes synchronously; the guard keeps them mapped for the whole
  // call, and dropping the last reference releases the decoder buffer when this scope ends.
  const EffectResult result = mInput->submit(desc);
  return result == EffectResult::Success;
}

void CpuVideoFrameSink::discard(std::shared_ptr<PixelBuffer> frame) {
  // A PixelBuffer returns to its producer when the last shared_ptr is dropped.
  static_cast<void>(frame);
}

void CpuVideoFrameSink::flush() {
  // The input node owns a bounded queue and follows the engine's DropOldest policy; there is no
  // platform frame to drop here.
}

} // namespace coral
