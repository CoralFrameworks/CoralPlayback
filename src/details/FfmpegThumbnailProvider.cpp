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

#include <coral/playback/FfmpegThumbnailProvider.h>

#include <utility>

#if defined(CORAL_PLAYBACK_HAS_FFMPEG)

#include <coral/media/PixelBufferCpu.h>
#include <coral/media/PixelBufferLockGuard.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/error.h>
#include <libavutil/mathematics.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace coral {
namespace {

/**
 * The number of frames decoded after the seek before the first frame at or after the requested
 * position is accepted. Long GOPs land on a keyframe far from the target, so a few frames are decoded
 * to move the picture closer; the cap keeps a broken stream from blocking the worker.
 */
constexpr int kMaxDecodedFrames = 120;

/** Initializes FFmpeg's network layer once for every provider in the process. */
std::once_flag& networkInitFlag() {
  static std::once_flag flag;
  return flag;
}

} // namespace

struct FfmpegThumbnailProvider::State {
  State(std::string source, const uint32_t width, const uint32_t height)
      : url(std::move(source)), maxWidth(width), maxHeight(height) {
  }

  ~State() {
    stopAndJoin();
    close();
  }

  /**
   * Stops the worker and joins it. The worker holds a strong reference to this object while it runs,
   * so `~State` only runs once the worker is done: the provider's destructor is what requests it.
   * Safe from the worker itself (a callback can be the last owner); joining one's own thread throws,
   * so the handle is detached there.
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
   * Asks the worker to exit without waiting for it, so a decode stuck inside FFmpeg cannot block
   * teardown; the worker's own reference keeps this object alive until `run` returns.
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
    while (true) {
      int64_t positionUs = 0;
      Callback callback;
      uint64_t requestGeneration = 0;
      {
        std::unique_lock<std::mutex> lock(mutex);
        condition.wait(lock, [this] { return stop || pending != nullptr; });
        if (stop) {
          return;
        }
        positionUs = pendingPositionUs;
        callback = std::move(pending);
        pending = nullptr;
        requestGeneration = generation;
      }
      if (!callback) {
        continue;
      }
      auto thumbnail = generate(positionUs);
      {
        const std::lock_guard<std::mutex> lock(mutex);
        if (stop || requestGeneration != generation) {
          continue;
        }
      }
      callback(std::move(thumbnail));
    }
  }

  /** Opens the media once; a media FFmpeg cannot open is not retried for every request. */
  bool open() {
    if (formatContext != nullptr) {
      return true;
    }
    if (openFailed) {
      return false;
    }

    std::call_once(networkInitFlag(), [] { avformat_network_init(); });
    AVFormatContext* format = nullptr;
    int result = avformat_open_input(&format, url.c_str(), nullptr, nullptr);
    if (result < 0 || format == nullptr) {
      avformat_close_input(&format);
      openFailed = true;
      return false;
    }
    result = avformat_find_stream_info(format, nullptr);
    if (result < 0) {
      avformat_close_input(&format);
      openFailed = true;
      return false;
    }

    const AVCodec* decoder = nullptr;
    const int streamIndex = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, &decoder, 0);
    if (streamIndex < 0 || decoder == nullptr) {
      avformat_close_input(&format);
      openFailed = true;
      return false;
    }
    AVCodecContext* codec = avcodec_alloc_context3(decoder);
    if (codec == nullptr ||
        avcodec_parameters_to_context(codec, format->streams[streamIndex]->codecpar) < 0 ||
        avcodec_open2(codec, decoder, nullptr) < 0) {
      avcodec_free_context(&codec);
      avformat_close_input(&format);
      openFailed = true;
      return false;
    }

    AVPacket* decodedPacket = av_packet_alloc();
    AVFrame* decodedFrame = av_frame_alloc();
    if (decodedPacket == nullptr || decodedFrame == nullptr) {
      av_packet_free(&decodedPacket);
      av_frame_free(&decodedFrame);
      avcodec_free_context(&codec);
      avformat_close_input(&format);
      openFailed = true;
      return false;
    }

    formatContext = format;
    codecContext = codec;
    packet = decodedPacket;
    frame = decodedFrame;
    videoStream = streamIndex;
    return true;
  }

  Thumbnail generate(const int64_t positionUs) {
    Thumbnail thumbnail;
    thumbnail.positionUs = positionUs;
    if (!open()) {
      return thumbnail;
    }

    AVStream* const stream = formatContext->streams[videoStream];
    const int64_t targetTimestamp =
      av_rescale_q(positionUs, AVRational{1, 1000000}, stream->time_base);
    int seek = av_seek_frame(formatContext, videoStream, targetTimestamp, AVSEEK_FLAG_BACKWARD);
    if (seek < 0) {
      // A demuxer that cannot seek by stream still accepts the global timestamp.
      seek = av_seek_frame(formatContext, -1, positionUs, AVSEEK_FLAG_BACKWARD);
    }
    if (seek < 0) {
      return thumbnail;
    }
    avcodec_flush_buffers(codecContext);
    eofSent = false;

    Thumbnail candidate;
    for (int decoded = 0; decoded < kMaxDecodedFrames && receiveFrame(); ++decoded) {
      const int64_t timestamp = frame->best_effort_timestamp != AV_NOPTS_VALUE
                                  ? frame->best_effort_timestamp
                                  : frame->pts;
      Thumbnail converted = convertFrame(positionUs);
      if (converted.frame != nullptr || candidate.frame == nullptr) {
        candidate = std::move(converted);
      }
      const bool reached = timestamp == AV_NOPTS_VALUE || timestamp >= targetTimestamp;
      av_frame_unref(frame);
      if (reached) {
        break;
      }
    }
    return candidate;
  }

  /** Reads and decodes until one frame is available, the stream ends or decoding fails. */
  bool receiveFrame() {
    while (true) {
      const int received = avcodec_receive_frame(codecContext, frame);
      if (received == 0) {
        return true;
      }
      if (received == AVERROR_EOF || received != AVERROR(EAGAIN) || eofSent) {
        return false;
      }
      const int read = av_read_frame(formatContext, packet);
      if (read == AVERROR(EAGAIN)) {
        continue;
      }
      if (read < 0) {
        avcodec_send_packet(codecContext, nullptr);
        eofSent = true;
        continue;
      }
      const bool isVideoPacket = packet->stream_index == videoStream;
      const int sent = isVideoPacket ? avcodec_send_packet(codecContext, packet) : 0;
      av_packet_unref(packet);
      if (isVideoPacket && sent < 0 && sent != AVERROR(EAGAIN)) {
        return false;
      }
    }
  }

  /** Converts the current decoded frame into a top-down CPU BGRA buffer of at most the maximum size. */
  Thumbnail convertFrame(const int64_t positionUs) {
    Thumbnail thumbnail;
    thumbnail.positionUs = positionUs;
    const int sourceWidth = frame->width;
    const int sourceHeight = frame->height;
    if (sourceWidth <= 0 || sourceHeight <= 0 || frame->format < 0) {
      return thumbnail;
    }

    const double scale = std::min(1.0, std::min(
      static_cast<double>(maxWidth) / static_cast<double>(sourceWidth),
      static_cast<double>(maxHeight) / static_cast<double>(sourceHeight)));
    const int targetWidth = std::max(1, static_cast<int>(sourceWidth * scale));
    const int targetHeight = std::max(1, static_cast<int>(sourceHeight * scale));
    std::vector<uint8_t> pixels(static_cast<size_t>(targetWidth) * targetHeight * 4);
    uint8_t* destination[4] = { pixels.data(), nullptr, nullptr, nullptr };
    int destinationStride[4] = { targetWidth * 4, 0, 0, 0 };

    swsContext = sws_getCachedContext(swsContext, sourceWidth, sourceHeight,
      static_cast<AVPixelFormat>(frame->format), targetWidth, targetHeight, AV_PIX_FMT_BGRA,
      SWS_BILINEAR, nullptr, nullptr, nullptr);
    if (swsContext == nullptr ||
        sws_scale(swsContext, frame->data, frame->linesize, 0, sourceHeight, destination,
          destinationStride) <= 0) {
      return thumbnail;
    }
    auto frameBuffer = PixelBuffer::createCpu(PixelFormat::kFormatBGRA, targetWidth, targetHeight);
    if (frameBuffer == nullptr) {
      return thumbnail;
    }
    PixelBufferPlane planes[4] = {};
    uint32_t planeCount = 0;
    PixelBufferLockGuard lock(frameBuffer);
    const size_t rowBytes = static_cast<size_t>(targetWidth) * 4;
    if (!lock.lock(PixelBufferLockMode::Write, planes, &planeCount) || planeCount < 1 ||
        planes[0].data == nullptr || planes[0].height < targetHeight ||
        planes[0].rowBytes <= 0 || static_cast<size_t>(planes[0].rowBytes) < rowBytes) {
      return thumbnail;
    }
    for (int row = 0; row < targetHeight; ++row) {
      std::memcpy(planes[0].data + static_cast<ptrdiff_t>(row) * planes[0].rowBytes,
                  pixels.data() + static_cast<size_t>(row) * rowBytes, rowBytes);
    }
    frameBuffer->setTimeUs(positionUs);
    thumbnail.frame = std::move(frameBuffer);
    return thumbnail;
  }

  void close() {
    if (swsContext != nullptr) {
      sws_freeContext(swsContext);
      swsContext = nullptr;
    }
    if (frame != nullptr) {
      av_frame_free(&frame);
    }
    if (packet != nullptr) {
      av_packet_free(&packet);
    }
    if (codecContext != nullptr) {
      avcodec_free_context(&codecContext);
    }
    if (formatContext != nullptr) {
      avformat_close_input(&formatContext);
    }
    videoStream = -1;
    eofSent = false;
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

  // Worker-thread state: created by open() on that thread and released by close() after it is joined.
  AVFormatContext* formatContext = nullptr;
  AVCodecContext* codecContext = nullptr;
  AVPacket* packet = nullptr;
  AVFrame* frame = nullptr;
  SwsContext* swsContext = nullptr;
  int videoStream = -1;
  bool openFailed = false;
  bool eofSent = false;
};

FfmpegThumbnailProvider::FfmpegThumbnailProvider(std::string url, const uint32_t maxWidth,
                                                 const uint32_t maxHeight)
    : mState(std::make_shared<State>(std::move(url), maxWidth, maxHeight)) {
  mState->worker = std::thread([state = mState] { state->run(); });
}

std::shared_ptr<FfmpegThumbnailProvider> FfmpegThumbnailProvider::create(
    std::string url, const uint32_t maxWidth, const uint32_t maxHeight) {
  if (url.empty() || maxWidth == 0 || maxHeight == 0) {
    return nullptr;
  }
  return std::shared_ptr<FfmpegThumbnailProvider>(
    new FfmpegThumbnailProvider(std::move(url), maxWidth, maxHeight));
}

bool FfmpegThumbnailProvider::isAvailable() noexcept { return true; }

FfmpegThumbnailProvider::~FfmpegThumbnailProvider() {
  if (mState != nullptr) {
    mState->requestStop();
  }
}

void FfmpegThumbnailProvider::requestThumbnail(const int64_t positionUs, Callback callback) {
  {
    const std::lock_guard<std::mutex> lock(mState->mutex);
    mState->pending = std::move(callback);
    mState->pendingPositionUs = positionUs;
    ++mState->generation;
  }
  mState->condition.notify_one();
}

void FfmpegThumbnailProvider::cancel() {
  {
    const std::lock_guard<std::mutex> lock(mState->mutex);
    mState->pending = nullptr;
    ++mState->generation;
  }
  mState->condition.notify_one();
}

} // namespace coral

#else // defined(CORAL_PLAYBACK_HAS_FFMPEG)

namespace coral {

bool FfmpegThumbnailProvider::isAvailable() noexcept { return false; }

std::shared_ptr<FfmpegThumbnailProvider> FfmpegThumbnailProvider::create(
    std::string url, const uint32_t maxWidth, const uint32_t maxHeight) {
  static_cast<void>(url);
  static_cast<void>(maxWidth);
  static_cast<void>(maxHeight);
  return nullptr;
}

FfmpegThumbnailProvider::~FfmpegThumbnailProvider() = default;

void FfmpegThumbnailProvider::requestThumbnail(const int64_t positionUs, Callback callback) {
  // No instance is ever created without FFmpeg; the definitions keep the class link-complete for a
  // caller that names it. A request is answered like the null provider's.
  if (!callback) {
    return;
  }
  Thumbnail thumbnail;
  thumbnail.positionUs = positionUs;
  callback(std::move(thumbnail));
}

void FfmpegThumbnailProvider::cancel() {}

} // namespace coral

#endif // defined(CORAL_PLAYBACK_HAS_FFMPEG)
