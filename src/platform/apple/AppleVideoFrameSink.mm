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

#include "AppleVideoFrameSink.h"

#include <coral/codec/HardwareVideo.h>
#include <coral/effect/platform/apple/AppleIOSurfaceInputNode.h>
#include <coral/media/ColorInfo.h>
#include <coral/media/PixelBuffer.h>
#include <minilog/log.h>

#include <IOSurface/IOSurface.h>
#include <VideoToolbox/VideoToolbox.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <utility>
#include <vector>

namespace coral {
namespace {

constexpr size_t kConversionSlotCount = 3;

void applyColorInfo(const ColorInfo& color, PixelBufferView* view) {
  view->bt709 = color.colorSpace == ColorInfo::SpaceType::kSpaceBT709;
  view->fullRange = color.colorRange == ColorInfo::RangeType::kRangeFull;
  view->bt2020 = color.colorSpace == ColorInfo::SpaceType::kSpaceBT2020;
  view->hdr = view->bt2020 &&
              (color.colorTransfer == ColorInfo::TransferType::kTransferST2084 ||
               color.colorTransfer == ColorInfo::TransferType::kTransferHLG);
  view->hdrTransfer = color.colorTransfer == ColorInfo::TransferType::kTransferHLG
                        ? EffectHdrTransfer::HLG
                        : EffectHdrTransfer::PQ;
}

void setInt(CFMutableDictionaryRef dictionary, CFStringRef key, const int32_t value) {
  const CFNumberRef number = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &value);
  if (number == nullptr) {
    return;
  }
  CFDictionarySetValue(dictionary, key, number);
  CFRelease(number);
}

/** Creates an IOSurface-backed BGRA pixel buffer the effect input can import. */
CVPixelBufferRef createBgraSurface(const uint32_t width, const uint32_t height) {
  CFMutableDictionaryRef attributes = CFDictionaryCreateMutable(
      kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
  if (attributes == nullptr) {
    return nullptr;
  }
  setInt(attributes, kCVPixelBufferWidthKey, static_cast<int32_t>(width));
  setInt(attributes, kCVPixelBufferHeightKey, static_cast<int32_t>(height));
  setInt(attributes, kCVPixelBufferPixelFormatTypeKey,
         static_cast<int32_t>(kCVPixelFormatType_32BGRA));
  CFDictionarySetValue(attributes, kCVPixelBufferMetalCompatibilityKey, kCFBooleanTrue);

  CFMutableDictionaryRef surfaceProperties = CFDictionaryCreateMutable(
      kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
  if (surfaceProperties != nullptr) {
    CFDictionarySetValue(attributes, kCVPixelBufferIOSurfacePropertiesKey, surfaceProperties);
    CFRelease(surfaceProperties);
  }

  CVPixelBufferRef buffer = nullptr;
  const CVReturn status = CVPixelBufferCreate(kCFAllocatorDefault, width, height,
                                              kCVPixelFormatType_32BGRA, attributes, &buffer);
  CFRelease(attributes);
  return status == kCVReturnSuccess ? buffer : nullptr;
}

} // namespace anonymous

struct AppleVideoFrameSink::State {
  struct Slot {
    CVPixelBufferRef buffer = nullptr;
    bool inUse = false;
  };

  State(const uint32_t w, const uint32_t h) : width(w), height(h) {
  }

  ~State() {
    if (transfer != nullptr) {
      VTPixelTransferSessionInvalidate(transfer);
      CFRelease(transfer);
      transfer = nullptr;
    }
    for (Slot& slot : slots) {
      if (slot.buffer != nullptr) {
        CVPixelBufferRelease(slot.buffer);
        slot.buffer = nullptr;
      }
    }
  }

  void releaseSlot(const size_t index) {
    const std::lock_guard<std::mutex> lock(mutex);
    if (index < slots.size()) {
      slots[index].inUse = false;
    }
  }

  /**
   * Ensures the conversion ring matches the decoder's surface size.
   *
   * <p>The application creates the input node with the track size it knows, but the decoder is the
   * authority on the surface extent. The ring is therefore built lazily from the first frame and
   * rebuilt if the stream changes size. A rebuild waits until the graph has returned every slot; a
   * frame that arrives while a slot is still in use is dropped rather than resized underneath it.
   */
  bool ensureSlots(const uint32_t surfaceWidth, const uint32_t surfaceHeight) {
    const std::lock_guard<std::mutex> lock(mutex);
    if (surfaceWidth == ringWidth && surfaceHeight == ringHeight && !slots.empty()) {
      return true;
    }
    for (const Slot& slot : slots) {
      if (slot.inUse) {
        return false;
      }
    }
    for (Slot& slot : slots) {
      if (slot.buffer != nullptr) {
        CVPixelBufferRelease(slot.buffer);
        slot.buffer = nullptr;
      }
    }
    slots.clear();
    slots.resize(kConversionSlotCount);
    for (Slot& slot : slots) {
      slot.buffer = createBgraSurface(surfaceWidth, surfaceHeight);
      if (slot.buffer == nullptr) {
        for (Slot& created : slots) {
          if (created.buffer != nullptr) {
            CVPixelBufferRelease(created.buffer);
            created.buffer = nullptr;
          }
        }
        slots.clear();
        ringWidth = 0;
        ringHeight = 0;
        return false;
      }
    }
    ringWidth = surfaceWidth;
    ringHeight = surfaceHeight;
    return true;
  }

  std::shared_ptr<AppleIOSurfaceInputNode> input;
  EffectBackend backend = EffectBackend::Default;
  uint32_t width = 0;
  uint32_t height = 0;
  uint32_t ringWidth = 0;
  uint32_t ringHeight = 0;
  VTPixelTransferSessionRef transfer = nullptr;
  std::vector<Slot> slots;
  mutable std::mutex mutex;
  std::function<void(void*, int64_t)> decodedFrameCallback;
  std::atomic<uint64_t> submitted { 0 };
  std::atomic<uint64_t> direct { 0 };
  std::atomic<uint64_t> converted { 0 };
  std::atomic<uint64_t> dropped { 0 };
  std::atomic_bool warnedRingFailure { false };
};

namespace {

/** Returns a conversion slot to the ring when the graph no longer samples its surface. */
class SlotLease final {
public:
  SlotLease(std::shared_ptr<AppleVideoFrameSink::State> state, const size_t index)
      : mState(std::move(state)), mIndex(index) {
  }

  ~SlotLease() {
    if (mState != nullptr) {
      mState->releaseSlot(mIndex);
    }
  }

  SlotLease(const SlotLease&) = delete;
  SlotLease& operator=(const SlotLease&) = delete;

private:
  std::shared_ptr<AppleVideoFrameSink::State> mState;
  size_t mIndex = 0;
};

PixelBufferView makeView(const IOSurfaceRef surface, const uint32_t width, const uint32_t height,
                         const int64_t positionUs, const ColorInfo& color,
                         std::shared_ptr<void> lifetime,
                         const EffectPixelFormat format = EffectPixelFormat::BGRA8,
                         const bool p010 = false) {
  PixelBufferView view;
  view.width = width;
  view.height = height;
  view.format = format;
  view.colorSpace = EffectColorSpace::SRGB;
  view.storage = PixelBufferStorageKind::IOSurface;
  view.capabilities = PixelBufferCapability::TextureSample;
  view.nativeKind = NativeHandleKind::IOSurface;
  view.nativeHandle = surface;
  view.source = EffectFrameSource::HardwareBuffer;
  view.p010 = p010;
  view.hdrMaxContentLightLevel = color.hdrStaticInfo.size() >= 25
    ? static_cast<uint32_t>((color.hdrStaticInfo[21] << 8) | color.hdrStaticInfo[22]) : 0;
  view.hdrMaxFrameAverageLightLevel = color.hdrStaticInfo.size() >= 25
    ? static_cast<uint32_t>((color.hdrStaticInfo[23] << 8) | color.hdrStaticInfo[24]) : 0;
  view.timestamp = RenderTime::fromTicks(positionUs, 1'000'000);
  // The token owns the decoded PixelBuffer (or the conversion-ring lease) for as long as the graph
  // may sample the surface: both the generic `owner` and the platform `lifetime` keep it alive.
  view.owner = lifetime;
  view.lifetime = std::move(lifetime);
  applyColorInfo(color, &view);
  return view;
}

} // namespace anonymous

AppleVideoFrameSink::AppleVideoFrameSink(std::shared_ptr<State> state,
                                         std::shared_ptr<AppleIOSurfaceInputNode> input)
    : mState(std::move(state)) {
  mState->input = std::move(input);
}

std::shared_ptr<AppleVideoFrameSink> AppleVideoFrameSink::create(
    std::shared_ptr<AppleIOSurfaceInputNode> input, const uint32_t width, const uint32_t height) {
  if (input == nullptr || width == 0 || height == 0) {
    return nullptr;
  }
  auto state = std::make_shared<State>(width, height);
  OSStatus status = VTPixelTransferSessionCreate(kCFAllocatorDefault, &state->transfer);
  if (status != noErr || state->transfer == nullptr) {
    MINILOG_ERROR("the Apple frame sink could not create a pixel transfer session ({})",
                  static_cast<int>(status));
    return nullptr;
  }
  VTSessionSetProperty(state->transfer, kVTPixelTransferPropertyKey_RealTime, kCFBooleanTrue);

  return std::shared_ptr<AppleVideoFrameSink>(
      new AppleVideoFrameSink(std::move(state), std::move(input)));
}

AppleVideoFrameSink::~AppleVideoFrameSink() = default;

void AppleVideoFrameSink::setEngineBackend(const EffectBackend backend) {
  mState->backend = backend;
}

PixelFormat AppleVideoFrameSink::processFormat() const {
  // Let the effect input convert the decoder's native NV12/P010 planes on Metal. Asking the decoder
  // for BGRA bypasses that path: VideoToolbox does the YUV-to-RGB conversion but no HDR-to-SDR tone
  // mapping, so an HLG/BT.2020 frame is handed to the graph as already-SDR sRGB and looks washed
  // out on an SDR display. The decoder selects P010 itself for an HDR stream when the request is
  // NV12, and the input's conversion then applies the transfer, BT.2020-to-BT.709 matrix and tone
  // mapper the graph is configured for. OpenGL/ES cannot import the bi-planar surface and keeps
  // the decoder's BGRA conversion.
  return mState != nullptr && mState->backend == EffectBackend::Metal
           ? PixelFormat::kFormatNV12
           : PixelFormat::kFormatBGRA;
}

void AppleVideoFrameSink::setDecodedFrameCallback(
        std::function<void(void*, int64_t)> callback) {
  if (mState == nullptr) return;
  mState->decodedFrameCallback = std::move(callback);
}

void AppleVideoFrameSink::setInputFormat(const std::shared_ptr<MediaFormat>& format) {
  // The conversion slots are sized from the aggregate's width/height, which the application takes
  // from the track. A mid-stream size change is rare and currently drops frames with one warning.
  static_cast<void>(format);
}

bool AppleVideoFrameSink::submit(std::shared_ptr<PixelBuffer> frame, const int64_t positionUs) {
  if (mState == nullptr || mState->input == nullptr || frame == nullptr) {
    return false;
  }
  void* nativeSurface = nullptr;
  uint32_t subresource = 0;
  if (!frame->nativeHandle(PixelBufferNativeHandleKind::IOSurface, &nativeSurface, &subresource) ||
      nativeSurface == nullptr) {
    // A CPU PixelBuffer has no IOSurface; the CPU sink is the fallback for that frame. The legacy
    // hardware sink only consumes the zero-copy storage.
    mState->dropped.fetch_add(1, std::memory_order_relaxed);
    return false;
  }
  auto* const surface = static_cast<IOSurfaceRef>(nativeSurface);
  const auto width = static_cast<uint32_t>(frame->width());
  const auto height = static_cast<uint32_t>(frame->height());
  if (width == 0 || height == 0) {
    mState->dropped.fetch_add(1, std::memory_order_relaxed);
    return false;
  }
  const auto color = frame->info().color;
  const auto frameFormat = frame->format();

  if (mState->decodedFrameCallback) {
    // The public callback contract still hands out a retained CVPixelBuffer. The unified handle
    // exposes the IOSurface; recreate a +1 wrapper for the observer and let it take ownership.
    CVPixelBufferRef callbackBuffer = nullptr;
    const CVReturn created = CVPixelBufferCreateWithIOSurface(kCFAllocatorDefault, surface,
                                                               nullptr, &callbackBuffer);
    if (created == kCVReturnSuccess && callbackBuffer != nullptr) {
      mState->decodedFrameCallback(callbackBuffer, positionUs);
    } else if (callbackBuffer != nullptr) {
      CVPixelBufferRelease(callbackBuffer);
    }
  }

  if (frameFormat == PixelFormat::kFormatBGRA) {
    // The decoder already produced the layout the input imports; publish its own surface and keep
    // the frame handle alive, through the view token, until the graph has finished with it.
    PixelBufferView view = makeView(surface, width, height, positionUs, color, frame);
    // VideoToolbox's 32BGRA output is display-referred SDR; do not run the HLG/PQ tone mapper over
    // it again. The UI compositor owns the final display conversion.
    view.bt709 = true;
    view.bt2020 = false;
    view.hdr = false;
    view.fullRange = true;
    if (mState->input->submit(view) != EffectResult::Success) {
      mState->dropped.fetch_add(1, std::memory_order_relaxed);
      return false;
    }
    mState->submitted.fetch_add(1, std::memory_order_relaxed);
    if (mState->direct.fetch_add(1, std::memory_order_relaxed) == 0) {
      MINILOG_INFO("the Apple sink samples the decoder's BGRA IOSurface directly");
    }
    return true;
  }

  if (frameFormat != PixelFormat::kFormatNV12 && frameFormat != PixelFormat::kFormatP010) {
    mState->dropped.fetch_add(1, std::memory_order_relaxed);
    return false;
  }

  // Metal can import the two 8-bit NV12 planes or the two 10-bit P010 planes directly. The input
  // node converts and tone-maps them in one GPU pass, and the decoder's own surface is sampled, so
  // no conversion ring is involved. An 8-bit HDR frame (which VideoToolbox should not produce) still
  // goes through the BGRA conversion fallback.
  const bool hdr = color.colorSpace == ColorInfo::SpaceType::kSpaceBT2020 &&
                   (color.colorTransfer == ColorInfo::TransferType::kTransferST2084 ||
                    color.colorTransfer == ColorInfo::TransferType::kTransferHLG);
  const bool p010 = frameFormat == PixelFormat::kFormatP010;
  if (mState->backend == EffectBackend::Metal && (p010 || !hdr)) {
    PixelBufferView view = makeView(surface, width, height, positionUs, color, frame,
                                    EffectPixelFormat::YUV420, p010);
    // The shader has to know the range of the samples in the decoder's surface, not the range the
    // container declares for the source. DarwinVideoDecoder creates its hardware surfaces as
    // `...420YpCbCr...VideoRange`, so a full-range HLG source still arrives limited-range here. The
    // IOSurface pixel format is the authoritative range of the mapped surface.
    const OSType surfaceFormat = IOSurfaceGetPixelFormat(surface);
    view.fullRange = surfaceFormat == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange ||
                     surfaceFormat == kCVPixelFormatType_420YpCbCr10BiPlanarFullRange;
    if (mState->input->submit(view) != EffectResult::Success) {
      mState->dropped.fetch_add(1, std::memory_order_relaxed);
      return false;
    }
    mState->submitted.fetch_add(1, std::memory_order_relaxed);
    if (mState->direct.fetch_add(1, std::memory_order_relaxed) == 0) {
      MINILOG_INFO("the Apple sink samples the decoder's NV12 IOSurface directly");
    }
    return true;
  }

  if (!mState->ensureSlots(width, height)) {
    if (!mState->warnedRingFailure.exchange(true)) {
      MINILOG_WARN("the Apple frame sink could not resize its conversion ring for {}x{}",
                   width, height);
    }
    mState->dropped.fetch_add(1, std::memory_order_relaxed);
    return false;
  }

  size_t index = kConversionSlotCount;
  {
    const std::lock_guard<std::mutex> lock(mState->mutex);
    for (size_t candidate = 0; candidate < mState->slots.size(); ++candidate) {
      if (!mState->slots[candidate].inUse) {
        mState->slots[candidate].inUse = true;
        index = candidate;
        break;
      }
    }
  }
  if (index == kConversionSlotCount) {
    mState->dropped.fetch_add(1, std::memory_order_relaxed);
    return false;
  }
  auto lease = std::make_shared<SlotLease>(mState, index);
  CVPixelBufferRef destination = mState->slots[index].buffer;

  // The transfer session works on CVPixelBuffer objects; the unified handle exposes the IOSurface,
  // so borrow it through a +1 CoreVideo wrapper that is released again immediately after the
  // synchronous transfer.
  CVPixelBufferRef transferSource = nullptr;
  const CVReturn created = CVPixelBufferCreateWithIOSurface(kCFAllocatorDefault, surface, nullptr,
                                                             &transferSource);
  if (created != kCVReturnSuccess || transferSource == nullptr) {
    if (transferSource != nullptr) {
      CVPixelBufferRelease(transferSource);
    }
    mState->dropped.fetch_add(1, std::memory_order_relaxed);
    return false;
  }
  const OSStatus status = VTPixelTransferSessionTransferImage(mState->transfer, transferSource,
                                                              destination);
  CVPixelBufferRelease(transferSource);
  if (status != noErr) {
    mState->dropped.fetch_add(1, std::memory_order_relaxed);
    return false;
  }
  IOSurfaceRef surfaceDestination = CVPixelBufferGetIOSurface(destination);
  if (surfaceDestination == nullptr) {
    mState->dropped.fetch_add(1, std::memory_order_relaxed);
    return false;
  }

  const PixelBufferView view = makeView(surfaceDestination, width, height, positionUs, color,
                                        std::move(lease));
  // The transfer is synchronous: the decoder's frame can be dropped at the end of this call, while
  // the ring slot lives on through the view token until the graph is done sampling it.
  if (mState->input->submit(view) != EffectResult::Success) {
    mState->dropped.fetch_add(1, std::memory_order_relaxed);
    return false;
  }
  mState->submitted.fetch_add(1, std::memory_order_relaxed);
  if (mState->converted.fetch_add(1, std::memory_order_relaxed) == 0) {
    MINILOG_INFO("the Apple sink converts NV12 to BGRA; the decoder did not honor the process format");
  }
  return true;
}

void AppleVideoFrameSink::discard(std::shared_ptr<PixelBuffer> frame) {
  // Dropping the last shared_ptr releases the decoder buffer through its storage release hook.
  static_cast<void>(frame);
}

void AppleVideoFrameSink::flush() {
  // The decoder buffers are returned as soon as the input node accepts a frame; conversion slots
  // return themselves through their leases, and the input node owns any surface token it still needs.
}

bool AppleVideoFrameSink::isZeroCopy() const {
  return mState != nullptr && mState->input != nullptr && mState->input->isZeroCopy();
}

uint64_t AppleVideoFrameSink::submittedFrameCount() const noexcept {
  return mState != nullptr ? mState->submitted.load(std::memory_order_relaxed) : 0;
}

uint64_t AppleVideoFrameSink::directFrameCount() const noexcept {
  return mState != nullptr ? mState->direct.load(std::memory_order_relaxed) : 0;
}

uint64_t AppleVideoFrameSink::convertedFrameCount() const noexcept {
  return mState != nullptr ? mState->converted.load(std::memory_order_relaxed) : 0;
}

uint64_t AppleVideoFrameSink::droppedFrameCount() const noexcept {
  return mState != nullptr ? mState->dropped.load(std::memory_order_relaxed) : 0;
}

} // namespace coral
