/*
 * Copyright (C) 2023 The Coral Project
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

#ifndef CORAL_PLAYBACK_DETAILS_DECODER_COUNTERS_H
#define CORAL_PLAYBACK_DETAILS_DECODER_COUNTERS_H

#include <atomic>
#include <cstdint>

namespace coral {

/**
 * Maintains decoder event counts, for debugging purposes only.
 *
 * <p>Counters are written from the playback thread only and read from any thread (the application's
 * statistics panel). They are atomics rather than plain integers for exactly that reason: the reads
 * used to race with the renderer thread, and a stats read is not worth a lock on the render path.
 */
class DecoderCounters final {
public:
  /**
   * The number of times a decoder has been initialized.
   */
  std::atomic<int> decoderInitCount{0};
  /**
   * The number of times a decoder has been released.
   */
  std::atomic<int> decoderReleaseCount{0};
  /**
   * The number of queued input buffers.
   */
  std::atomic<int> inputBufferCount{0};
  /**
   * The number of skipped input buffers.
   * <p>
   * A skipped input buffer is an input buffer that was deliberately not sent to
   * the decoder.
   */
  std::atomic<int> skippedInputBufferCount{0};
  /**
   * The number of rendered output buffers.
   */
  std::atomic<int> renderedOutputBufferCount{0};
  /**
   * The number of skipped output buffers.
   * <p>
   * A skipped output buffer is an output buffer that was deliberately not
   * rendered.
   */
  std::atomic<int> skippedOutputBufferCount{0};
  /**
   * The number of dropped buffers.
   * <p>
   * A dropped buffer is an buffer that was supposed to be decoded/rendered, but
   * was instead dropped because it could not be rendered in time.
   */
  std::atomic<int> droppedBufferCount{0};
  /**
   * The maximum number of dropped buffers without an interleaving rendered
   * output buffer. <p> Skipped output buffers are ignored for the purposes of
   * calculating this value.
   */
  std::atomic<int> maxConsecutiveDroppedBufferCount{0};
  /**
   * The number of times all buffers to a keyframe were dropped.
   * <p>
   * Each time buffers to a keyframe are dropped, this counter is increased by
   * one, and the dropped buffer counters are increased by one (for the current
   * output buffer) plus the number of buffers dropped from the source to
   * advance to the keyframe.
   */
  std::atomic<int> droppedToKeyframeCount{0};
  /**
   * The sum of the video frame processing offsets in microseconds.
   */
  std::atomic<int64_t> totalVideoFrameProcessingOffsetUs{0};
  /**
   * The number of video frame processing offsets added.
   */
  std::atomic<int> videoFrameProcessingOffsetCount{0};

  DecoderCounters() = default;

  DecoderCounters(const DecoderCounters& other) { *this = other; }

  DecoderCounters& operator=(const DecoderCounters& other) {
    if (this == &other) return *this;
    decoderInitCount.store(other.decoderInitCount.load(std::memory_order_relaxed), std::memory_order_relaxed);
    decoderReleaseCount.store(other.decoderReleaseCount.load(std::memory_order_relaxed), std::memory_order_relaxed);
    inputBufferCount.store(other.inputBufferCount.load(std::memory_order_relaxed), std::memory_order_relaxed);
    skippedInputBufferCount.store(other.skippedInputBufferCount.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
    renderedOutputBufferCount.store(other.renderedOutputBufferCount.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
    skippedOutputBufferCount.store(other.skippedOutputBufferCount.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
    droppedBufferCount.store(other.droppedBufferCount.load(std::memory_order_relaxed), std::memory_order_relaxed);
    maxConsecutiveDroppedBufferCount.store(other.maxConsecutiveDroppedBufferCount.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
    droppedToKeyframeCount.store(other.droppedToKeyframeCount.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
    totalVideoFrameProcessingOffsetUs.store(other.totalVideoFrameProcessingOffsetUs.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
    videoFrameProcessingOffsetCount.store(other.videoFrameProcessingOffsetCount.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
    return *this;
  }

  DecoderCounters operator+(const DecoderCounters& other) {
    decoderInitCount += other.decoderInitCount.load(std::memory_order_relaxed);
    decoderReleaseCount += other.decoderReleaseCount.load(std::memory_order_relaxed);
    inputBufferCount += other.inputBufferCount.load(std::memory_order_relaxed);
    skippedInputBufferCount += other.skippedInputBufferCount.load(std::memory_order_relaxed);
    renderedOutputBufferCount += other.renderedOutputBufferCount.load(std::memory_order_relaxed);
    skippedOutputBufferCount += other.skippedOutputBufferCount.load(std::memory_order_relaxed);
    droppedBufferCount += other.droppedBufferCount.load(std::memory_order_relaxed);
    maxConsecutiveDroppedBufferCount += other.maxConsecutiveDroppedBufferCount.load(std::memory_order_relaxed);
    droppedToKeyframeCount += other.droppedToKeyframeCount.load(std::memory_order_relaxed);
    totalVideoFrameProcessingOffsetUs += other.totalVideoFrameProcessingOffsetUs.load(std::memory_order_relaxed);
    videoFrameProcessingOffsetCount += other.videoFrameProcessingOffsetCount.load(std::memory_order_relaxed);
    return *this;
  }

  /** Records one video frame processing offset, in microseconds. */
  void addVideoFrameProcessingOffset(const int64_t offsetUs) {
    totalVideoFrameProcessingOffsetUs += offsetUs;
    ++videoFrameProcessingOffsetCount;
  }
};

} // namespace coral

#endif // CORAL_PLAYBACK_DETAILS_DECODER_COUNTERS_H
