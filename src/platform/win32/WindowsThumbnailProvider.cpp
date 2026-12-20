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

#include <coral/playback/win32/WindowsThumbnailProvider.h>

#if defined(_WIN32)

// `windows.h` defines `min` and `max` as macros unless `NOMINMAX` is set, which breaks every
// `std::min`/`std::max` in this file, and `WIN32_LEAN_AND_MEAN` keeps the SDK headers that are not
// used out of the translation unit. Both are set before any header includes `windows.h`.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <coral/media/PixelBuffer.h>
#include <coral/media/PixelBufferLockGuard.h>

#include <mfapi.h>
#include <mferror.h>
// `mfreadwrite.h` declares its functions against the interfaces of `mfidl.h` (`IMFMediaSource`,
// `IMFAttributes`, `IMFMediaSink`); recent SDKs no longer pull that header in themselves.
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>
#include <windows.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstring>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace coral {
namespace {

using Microsoft::WRL::ComPtr;

std::wstring utf8ToWide(const std::string& value) {
  if (value.empty()) {
    return {};
  }
  const int length = MultiByteToWideChar(CP_UTF8, 0, value.c_str(),
    static_cast<int>(value.size()), nullptr, 0);
  if (length <= 0) {
    return {};
  }
  std::wstring result(static_cast<size_t>(length), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()),
    result.data(), length);
  return result;
}

} // namespace

struct WindowsThumbnailProvider::State {
  State(std::string source, const uint32_t w, const uint32_t h)
      : url(std::move(source)), maxWidth(w), maxHeight(h) {
  }

  ~State() { stopAndJoin(); }

  /**
   * Stops the worker and joins it.
   *
   * <p>The worker holds a strong reference to this object for as long as it runs (which is what keeps
   * the state alive while a callback is executing), so `~State` alone would never run while a worker
   * exists: the explicit request below is what stops it, and the provider's destructor is what makes
   * the request.
   *
   * <p>Safe to call from the worker itself: an in-flight thumbnail can be the last owner. Joining
   * one's own thread throws, so the handle is detached there.
   */
  void stopAndJoin() {
    {
      const std::lock_guard<std::mutex> lock(mutex);
      stop = true;
      pending = nullptr;
      ++generation;
    }
    condition.notify_all();
    if (worker.joinable()) {
      if (worker.get_id() == std::this_thread::get_id()) {
        worker.detach();
      } else {
        worker.join();
      }
    }
  }

  /**
   * Asks the worker to exit without waiting for it. The provider's destructor uses this so that a
   * thumbnail decode stuck inside Media Foundation cannot block teardown; the worker's own reference
   * keeps this object alive until `run` returns, and `~State` then reaps the handle.
   */
  void requestStop() {
    {
      const std::lock_guard<std::mutex> lock(mutex);
      stop = true;
      pending = nullptr;
      ++generation;
    }
    condition.notify_all();
  }

  void run() {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool comInitialized = SUCCEEDED(com);
    if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_NOSOCKET))) {
      if (comInitialized) {
        CoUninitialize();
      }
      return;
    }
    // Every Media Foundation object has to be released *before* MFShutdown: shutting the platform
    // down while the source reader (and its hardware decode surfaces) is still alive crashes inside
    // the runtime. The scope below enforces that order now that the worker stops at the end of a
    // session instead of leaking.
    {
      const std::wstring wideUrl = utf8ToWide(url);
      ComPtr<IMFSourceReader> reader;
      ComPtr<IMFAttributes> attributes;
      if (SUCCEEDED(MFCreateAttributes(&attributes, 2))) {
        attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
      }
      if (!wideUrl.empty() &&
          SUCCEEDED(MFCreateSourceReaderFromURL(wideUrl.c_str(), attributes.Get(), &reader))) {
        reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
        reader->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);
        ComPtr<IMFMediaType> outputType;
        if (SUCCEEDED(MFCreateMediaType(&outputType))) {
          outputType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
          outputType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
          reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, outputType.Get());
        }

        while (true) {
          int64_t positionUs = 0;
          Callback callback;
          uint64_t requestGeneration = 0;
          {
            std::unique_lock<std::mutex> lock(mutex);
            condition.wait(lock, [this] { return stop || pending != nullptr; });
            if (stop) {
              break;
            }
            positionUs = pendingPositionUs;
            callback = std::move(pending);
            pending = nullptr;
            requestGeneration = generation;
          }
          if (!callback) {
            continue;
          }
          auto thumbnail = generate(reader.Get(), positionUs);
          {
            const std::lock_guard<std::mutex> lock(mutex);
            if (stop || requestGeneration != generation) {
              continue;
            }
          }
          callback(std::move(thumbnail));
        }
      }
    }

    MFShutdown();
    if (comInitialized) {
      CoUninitialize();
    }
  }

  Thumbnail generate(IMFSourceReader* reader, const int64_t positionUs) {
    Thumbnail thumbnail;
    thumbnail.positionUs = positionUs;
    if (reader == nullptr) {
      return thumbnail;
    }
    PROPVARIANT position;
    PropVariantInit(&position);
    position.vt = VT_I8;
    position.hVal.QuadPart = positionUs * 10;
    const HRESULT seek = reader->SetCurrentPosition(GUID_NULL, position);
    PropVariantClear(&position);
    if (FAILED(seek)) {
      return thumbnail;
    }

    ComPtr<IMFSample> sample;
    for (int attempt = 0; attempt < 120; ++attempt) {
      DWORD streamFlags = 0;
      LONGLONG timestamp = 0;
      sample.Reset();
      const HRESULT read = reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr,
        &streamFlags, &timestamp, &sample);
      if (FAILED(read) || (streamFlags & MF_SOURCE_READERF_ERROR) != 0 ||
          (streamFlags & MF_SOURCE_READERF_ENDOFSTREAM) != 0) {
        return thumbnail;
      }
      if (sample != nullptr) {
        break;
      }
    }
    if (sample == nullptr) {
      return thumbnail;
    }

    ComPtr<IMFMediaType> currentType;
    UINT32 width = 0;
    UINT32 height = 0;
    if (FAILED(reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, &currentType)) ||
        FAILED(MFGetAttributeSize(currentType.Get(), MF_MT_FRAME_SIZE, &width, &height)) ||
        width == 0 || height == 0) {
      return thumbnail;
    }
    // A positive default stride is top-down; a negative one is the bottom-up DIB layout. The source
    // reader normally hands back top-down RGB32, but respecting the declared stride keeps a decoder
    // that returns the legacy layout from producing a vertically mirrored thumbnail.
    UINT32 strideValue = 0;
    const int32_t signedStride =
            SUCCEEDED(currentType->GetUINT32(MF_MT_DEFAULT_STRIDE, &strideValue))
                    ? static_cast<int32_t>(strideValue)
                    : static_cast<int32_t>(width * 4);
    const bool bottomUp = signedStride < 0;
    UINT32 mfRotation = 0;
    (void) currentType->GetUINT32(MF_MT_VIDEO_ROTATION, &mfRotation);
    ComPtr<IMFMediaBuffer> buffer;
    if (FAILED(sample->ConvertToContiguousBuffer(&buffer)) || buffer == nullptr) {
      return thumbnail;
    }
    BYTE* data = nullptr;
    DWORD length = 0;
    if (FAILED(buffer->Lock(&data, nullptr, &length)) || data == nullptr) {
      return thumbnail;
    }
    const size_t rowBytes = static_cast<size_t>(width) * 4;
    const size_t required = rowBytes * height;
    if (length < required) {
      buffer->Unlock();
      return thumbnail;
    }
    const double scale = std::min(1.0, std::min(
      static_cast<double>(maxWidth) / static_cast<double>(width),
      static_cast<double>(maxHeight) / static_cast<double>(height)));
    const UINT32 targetWidth = std::max<UINT32>(1, static_cast<UINT32>(width * scale));
    const UINT32 targetHeight = std::max<UINT32>(1, static_cast<UINT32>(height * scale));
    std::vector<uint8_t> pixels(static_cast<size_t>(targetWidth) * targetHeight * 4);
    if (targetWidth == width && targetHeight == height) {
      for (UINT32 y = 0; y < height; ++y) {
        const UINT32 sourceY = bottomUp ? height - 1 - y : y;
        const BYTE* source = data + static_cast<size_t>(sourceY) * rowBytes;
        std::copy(source, source + rowBytes, pixels.data() + static_cast<size_t>(y) * rowBytes);
      }
    } else {
      for (UINT32 y = 0; y < targetHeight; ++y) {
        const UINT32 sampledY = std::min(height - 1, y * height / targetHeight);
        const UINT32 sourceY = bottomUp ? height - 1 - sampledY : sampledY;
        for (UINT32 x = 0; x < targetWidth; ++x) {
          const UINT32 sourceX = std::min(width - 1, x * width / targetWidth);
          std::copy(data + static_cast<size_t>(sourceY) * rowBytes + sourceX * 4,
            data + static_cast<size_t>(sourceY) * rowBytes + sourceX * 4 + 4,
            pixels.data() + (static_cast<size_t>(y) * targetWidth + x) * 4);
        }
      }
    }
    buffer->Unlock();
    auto frame = PixelBuffer::createCpu(PixelFormat::kFormatBGRA,
        static_cast<int>(targetWidth), static_cast<int>(targetHeight));
    if (frame == nullptr) {
      return thumbnail;
    }
    PixelBufferPlane planes[4] = {};
    uint32_t planeCount = 0;
    PixelBufferLockGuard lock(frame);
    const size_t rowBytes = static_cast<size_t>(targetWidth) * 4;
    if (!lock.lock(PixelBufferLockMode::Write, planes, &planeCount) || planeCount < 1 ||
        planes[0].data == nullptr || planes[0].height < static_cast<int>(targetHeight) ||
        planes[0].rowBytes <= 0 || static_cast<size_t>(planes[0].rowBytes) < rowBytes) {
      return thumbnail;
    }
    for (UINT32 row = 0; row < targetHeight; ++row) {
      std::memcpy(planes[0].data + static_cast<ptrdiff_t>(row) * planes[0].rowBytes,
                  pixels.data() + static_cast<size_t>(row) * rowBytes, rowBytes);
    }
    frame->setTimeUs(positionUs);
    frame->setRotationDegrees(static_cast<int>(mfRotation));
    thumbnail.frame = std::move(frame);
    return thumbnail;
  }

  const std::string url;
  const uint32_t maxWidth;
  const uint32_t maxHeight;
  std::mutex mutex;
  std::condition_variable condition;
  Callback pending;
  int64_t pendingPositionUs = 0;
  uint64_t generation = 0;
  bool stop = false;
  std::thread worker;
};

WindowsThumbnailProvider::WindowsThumbnailProvider(std::string url, const uint32_t maxWidth,
                                                   const uint32_t maxHeight)
    : mState(std::make_shared<State>(std::move(url), maxWidth, maxHeight)) {
  mState->worker = std::thread([state = mState] { state->run(); });
}

std::shared_ptr<WindowsThumbnailProvider> WindowsThumbnailProvider::create(
    std::string url, const uint32_t maxWidth, const uint32_t maxHeight) {
  if (url.empty() || maxWidth == 0 || maxHeight == 0) {
    return nullptr;
  }
  return std::shared_ptr<WindowsThumbnailProvider>(
      new WindowsThumbnailProvider(std::move(url), maxWidth, maxHeight));
}

WindowsThumbnailProvider::~WindowsThumbnailProvider() {
  if (mState != nullptr) {
    mState->requestStop();
  }
}

void WindowsThumbnailProvider::requestThumbnail(const int64_t positionUs, Callback callback) {
  {
    const std::lock_guard<std::mutex> lock(mState->mutex);
    mState->pending = std::move(callback);
    mState->pendingPositionUs = positionUs;
    ++mState->generation;
  }
  mState->condition.notify_one();
}

void WindowsThumbnailProvider::cancel() {
  {
    const std::lock_guard<std::mutex> lock(mState->mutex);
    mState->pending = nullptr;
    ++mState->generation;
  }
  mState->condition.notify_one();
}

} // namespace coral

#endif // defined(_WIN32)
