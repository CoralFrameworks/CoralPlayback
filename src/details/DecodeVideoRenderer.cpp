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

#include "DecodeVideoRenderer.h"
#include "TraceUtil.h"
#include "VideoEffectGraph.h"

#include <coral/playback/VideoFrameSink.h>

#include <coral/core/time/SystemClock.h>

#include <coral/effect/EffectEngine.h>

#include <coral/codec/MediaCodecFactory.h>
#include <coral/media/registry/MediaEngine.h>
#include <coral/codec/Utilities.h>
#include <coral/media/Utilities.h>
#include <minilog/log.h>

#include <cstring>

namespace coral {

DecodeVideoRenderer::DecodeVideoRenderer()
  : BaseRenderer(MediaType::kMediaTypeVideo),
    mAllowedJoiningTimeMs(Definitions::kTimeUnset),
    mMaxDroppedFramesToNotify(50),
    mRenderType(RENDER_TYPE_NONE),
    mDecoderReinitializationState(kReinitializationStateNone),
    mDecoderReceivedBuffers(false),
    mRenderedFirstFrameAfterReset(false),
    mMayRenderFirstFrameAfterEnableIfNotStarted(false),
    mRenderedFirstFrameAfterEnable(false),
    initialPositionUs(Definitions::kTimeUnset),
    mJoiningDeadlineMs(Definitions::kTimeUnset),
    mCatchUpDeadlineMs(Definitions::kTimeUnset),
    mLastRenderedTimeUs(Definitions::kTimeUnset),
    mWaitingForFirstSampleInFormat(false),
    mInputStreamEnded(false),
    mOutputStreamEnded(false),
    mReportedWidth(0),
    mReportedHeight(0),
    mDroppedFrameAccumulationStartTimeMs(Definitions::kTimeUnset),
    mDroppedFrames(0),
    mConsecutiveDroppedFrameCount(0),
    mBuffersInCodecCount(0),
    mLastRenderTimeUs(0),
    mOutputStreamOffsetUs(0) {
  clearReportedVideoSize();
  flagsOnlyBuffer = AVPacketBuffer::newFlagsOnlyInstance();
  mFormatQueue = std::make_unique<TimedFormatQueue>();
  mFrameReleaseHelper = std::make_unique<VideoFrameReleaseHelper>();
}

DecodeVideoRenderer::~DecodeVideoRenderer() {
  releaseDecoder();
  mInputFormat.reset();
  mVideoEffectGraph.reset();
  if (mSurface != nullptr) {
    mSurface->release();
  }
  mSurface.reset();
  flagsOnlyBuffer.reset();
  mFormatQueue.reset();
}

void DecodeVideoRenderer::setVideoEffectGraph(std::shared_ptr<VideoEffectGraph> graph) {
  mVideoEffectGraph = std::move(graph);
  if (mVideoEffectGraph != nullptr) {
    // Presentation belongs to the graph's output node. A legacy window surface must not stay
    // configured on the decoder; the effect sink provides its own decoder surface through
    // setVideoFrameSink().
    if (mSurface != nullptr) {
      mSurface->release();
      mSurface.reset();
    }
    mRenderType = RenderType::RENDER_TYPE_NONE;
  } else {
    if (mFrameSink != nullptr) {
      mFrameSink->flush();
    }
    mFrameSink.reset();
    mEffectDecoderSurface.reset();
  }
}

void DecodeVideoRenderer::setVideoFrameSink(std::shared_ptr<VideoFrameSink> sink,
  std::shared_ptr<VideoSurface> decoderSurface) {
  mFrameSink = std::move(sink);
  mEffectDecoderSurface = std::move(decoderSurface);
  if (mFrameSink != nullptr) {
    mFrameSink->setInputFormat(mInputFormat);
  }
  if (mVideoEffectGraph != nullptr) {
    // A sink installed after the decoder already exists has to reconfigure it with the new surface,
    // or the decoder would keep writing into the previous one.
    if (mVideoDecoder != nullptr) {
      releaseDecoder();
      maybeInitDecoder();
    }
    onOutputChanged();
  }
}

void DecodeVideoRenderer::render(int64_t positionUs, int64_t elapsedRealtimeUs) {
  if (mOutputStreamEnded) {
    return;
  }

  if (mInputFormat == nullptr) {
    auto& formatHolder = getFormatHolder();
    flagsOnlyBuffer->clear();
    auto result = readSource(formatHolder, flagsOnlyBuffer.get(), true);
    if (result == ReadDataResult::kResultFormatRead) {
      onInputFormatChanged(formatHolder);
    } else if (result == ReadDataResult::kResultBufferRead) {
      // End of stream read having not read a format.
      mInputStreamEnded = true;
      mOutputStreamEnded = true;
      return;
    } else {
      // We still don't have a format and can't make progress without one.
      return;
    }
  }

  // If we don't have a decoder yet, we need to instantiate one.
  maybeInitDecoder();

  if (mVideoDecoder != nullptr) {
    TraceUtil::beginSection("drainAndFeed");
    const int64_t renderStartTimeMs = SystemClock::CurrentTimeMillis();
    // A source can report a format without handing out a sample (HLS re-reports its track format for
    // every segment). feedInputBuffer() returns true for a format, so an unbounded loop spins there
    // forever and the playback thread never returns to its message looper: the stop message then
    // timed out and the player was abandoned. Bound the work of one render pass like ExoPlayer's
    // render time limit (10 ms).
    constexpr int64_t kRenderTimeLimitMs = 10;
    const auto withinBudget = [renderStartTimeMs] {
      return SystemClock::CurrentTimeMillis() - renderStartTimeMs < kRenderTimeLimitMs;
    };
    while (drainOutputBuffer(positionUs, elapsedRealtimeUs) && withinBudget()) {
    }
    while (feedInputBuffer() && withinBudget()) {
    }
    TraceUtil::endSection();
    // A hardware decoder only reports its accelerator after the first frame it decoded: a device
    // that was opened can still hand the stream back to software for an unsupported profile. The
    // statistics panel and the shell read the published name/flag, so keep them current while the
    // decoder runs instead of freezing the state seen at construction.
    const char* decoderName = mVideoDecoder->getName();
    const bool hardware = mVideoDecoder->isHardwareAccelerated();
    bool changed = hardware != mDecoderHardware.load(std::memory_order_relaxed);
    if (!changed) {
      const std::lock_guard<std::mutex> lock(mDecoderInfoMutex);
      changed = mDecoderName != (decoderName != nullptr ? decoderName : "");
    }
    if (changed) {
      publishDecoderInfo();
    }
  }
}

void DecodeVideoRenderer::handleMessage(int type, const Message* msg) {
  if (msg == nullptr) {
    return;
  }
  if (type == MSG_SET_SURFACE) {
    setOutputSurface(UseSharedMsgData<VideoSurface>(msg->msgData));
  } else if (type == MSG_SET_SCALING_MODE) {
    auto mode = UseMessageData<int>(msg->msgData);
  }
}

bool DecodeVideoRenderer::isReady() {
  if (mInputFormat != nullptr
      && (isSourceReady() || mOutputBuffer != nullptr)
      && (mRenderedFirstFrameAfterReset || !hasOutput())) {
    // Ready. If we were joining then we've now joined, so clear the joining
    // deadline.
    mJoiningDeadlineMs = Definitions::kTimeUnset;
    return true;
  } else if (mJoiningDeadlineMs == Definitions::kTimeUnset) {
    // Not joining.
    return false;
  } else if (SystemClock::CurrentTimeMillis() < mJoiningDeadlineMs) {
    return true;
  } else {
    // The joining deadline has been exceeded. Give up and clear the deadline.
    mJoiningDeadlineMs = Definitions::kTimeUnset;
    return false;
  }
}

bool DecodeVideoRenderer::isEnded() {
  return mOutputStreamEnded;
}

void DecodeVideoRenderer::setPausedSeekPreview(const bool active, const int64_t decodeSpanUs) {
  mPausedSeekPreviewActive = active;
  if (active) {
    mPausedSeekKeyframeRendered = false;
    mPausedSeekTargetRendered = false;
    mPausedSeekDecodeSpanUs = decodeSpanUs;
    mPausedSeekFirstInputUs = Definitions::kTimeUnset;
    mPausedSeekTargetTimeUs = Definitions::kTimeUnset;
  }
}

SelectionCapabilities::Capabilities
DecodeVideoRenderer::supportsFormat(const std::shared_ptr<MediaFormat>& format) {
  if (!format->isVideo()) {
    return SelectionCapabilities::create(FORMAT_UNSUPPORTED_TYPE);
  }
  return SelectionCapabilities::create(FORMAT_HANDLED, ADAPTIVE_SEAMLESS, TUNNELING_NOT_SUPPORTED);
}

void DecodeVideoRenderer::onEnabled(bool joining, bool mayRenderStartOfStream) {
  decoderCounters = DecoderCounters();
  mMayRenderFirstFrameAfterEnableIfNotStarted = mayRenderStartOfStream;
  mRenderedFirstFrameAfterEnable = false;
}

void DecodeVideoRenderer::onPositionReset(int64_t positionUs, bool joining) {
  mFrameReleaseHelper->onPositionReset();
  mFrameIndex = 0;
  mCurrentFrameIndex = -1;
  mCurrentFrameDurationNs = -1;
  mLastFramePresentationUs = -1;
  mInputStreamEnded = false;
  mOutputStreamEnded = false;
  clearRenderedFirstFrame();
  initialPositionUs = Definitions::kTimeUnset;
  mConsecutiveDroppedFrameCount = 0;
  mLastRenderedTimeUs = Definitions::kTimeUnset;
  // A seek makes the following frames late until the renderer restarted from the new position, so
  // they are rendered rather than dropped.
  beginCatchUp();
  if (mVideoDecoder != nullptr) {
    flushDecoder();
  }
  if (joining) {
    setJoiningDeadlineMs();
  } else {
    mJoiningDeadlineMs = Definitions::kTimeUnset;
  }
}

void DecodeVideoRenderer::onStarted() {
  mFrameReleaseHelper->onStarted();
  mDroppedFrames = 0;
  mDroppedFrameAccumulationStartTimeMs = SystemClock::CurrentTimeMillis();
  mLastRenderTimeUs =
    mDroppedFrameAccumulationStartTimeMs * Definitions::kMicrosPerMillisecond;
  mLastRenderedTimeUs = Definitions::kTimeUnset;
}

void DecodeVideoRenderer::onStopped() {
  mFrameReleaseHelper->onStopped();
  mJoiningDeadlineMs = Definitions::kTimeUnset;
  mCatchUpDeadlineMs = Definitions::kTimeUnset;
  maybeNotifyDroppedFrames();
}

void DecodeVideoRenderer::onDisabled() {
  mFrameReleaseHelper->onPositionReset();
  mFrameIndex = 0;
  mCurrentFrameIndex = -1;
  mCurrentFrameDurationNs = -1;
  mLastFramePresentationUs = -1;
  mInputFormat.reset();
  mCatchUpDeadlineMs = Definitions::kTimeUnset;
  mLastRenderedTimeUs = Definitions::kTimeUnset;
  clearReportedVideoSize();
  clearRenderedFirstFrame();
  releaseDecoder();
}

void DecodeVideoRenderer::onReset() {
  // do nothing
}

void DecodeVideoRenderer::onStreamChanged(const std::vector<std::shared_ptr<MediaFormat>>& formats,
  int64_t startPositionUs,
  int64_t offsetUs) {
  mOutputStreamOffsetUs = offsetUs;
}

void DecodeVideoRenderer::onDecoderInitialized(const std::string& name,
  int64_t initializedTimestampMs,
  int64_t initializationDurationMs) {
  //    eventDispatcher->decoderInitialized(name, initializedTimestampMs,
  //    initializationDurationMs);
}

void DecodeVideoRenderer::flushDecoder() {
  mBuffersInCodecCount = 0;
  if (mFrameSink != nullptr) {
    mFrameSink->flush();
  }
  if (mDecoderReinitializationState != kReinitializationStateNone) {
    releaseDecoder();
    maybeInitDecoder();
  } else {
    mInputBuffer.reset();
    mOutputBuffer.reset();
    // Only the Darwin decoder has a flush that is safe while its decode session is live: it
    // recreates the VT session from the existing format without rebuilding the decoder. The same
    // build can still be using the ffcodec decoder on Apple -- the software decoder or a fallback
    // that replaced the platform decoder -- and its flush races with the decode thread and can
    // touch buffers the thread has already released (the crash is inside
    // SimpleDecoder::releaseInputBufferInternal). Recreate the decoder for those, as every
    // non-Apple renderer does.
    const char* decoderName = mVideoDecoder != nullptr ? mVideoDecoder->getName() : nullptr;
    const bool canFlushInPlace = decoderName != nullptr &&
                                 std::strcmp(decoderName, "DarwinVideoDecoder") == 0;
    if (canFlushInPlace) {
      mVideoDecoder->flush();
      mVideoDecoder->start();
    } else {
      // Release and reinitialize synchronously, leaving the renderer with the same clean state.
      releaseDecoder();
      maybeInitDecoder();
    }
    mDecoderReceivedBuffers = false;
  }
}

void DecodeVideoRenderer::releaseDecoder() {
  if (mFrameSink != nullptr) {
    mFrameSink->flush();
  }
  mInputBuffer.reset();
  mOutputBuffer.reset();
  mDecoderReinitializationState = kReinitializationStateNone;
  mDecoderReceivedBuffers = false;
  mBuffersInCodecCount = 0;
  if (mVideoDecoder != nullptr) {
    mVideoDecoder->stop();
    mVideoDecoder->release();
  }
  mVideoDecoder.reset();
}

void DecodeVideoRenderer::setRotationOverride(const int degrees) {
  mRotationOverrideDegrees.store(degrees, std::memory_order_relaxed);
  applyRotation();
}

void DecodeVideoRenderer::applyRotation() {
  if (mVideoEffectGraph == nullptr) {
    return;
  }
  const int override = mRotationOverrideDegrees.load(std::memory_order_relaxed);
  const int degrees = override >= 0 ? override
                                    : (mInputFormat != nullptr ? mInputFormat->getRotation() : 0);
  mVideoEffectGraph->setVideoRotation(degrees);
}
void DecodeVideoRenderer::onInputFormatChanged(FormatHolder& formatHolder) {
  if (formatHolder.format == nullptr) {
    // See DecodeAudioRenderer::onInputFormatChanged: a format read without a format is ignored rather
    // than dereferenced.
    MINILOG_WARN("A format read carried no format; it is ignored");
    return;
  }
  const bool drmSessionChanged = mDrmSession != formatHolder.drmSession;
  auto oldFormat = std::move(mInputFormat);
  mInputFormat = formatHolder.format;
  mDrmSession = formatHolder.drmSession;
  if (mVideoDecoder != nullptr && oldFormat != nullptr && canKeepCodec(oldFormat, mInputFormat) &&
      VideoColorInfo::fromMediaColorInfo(oldFormat->getColorInfo()) ==
      VideoColorInfo::fromMediaColorInfo(mInputFormat->getColorInfo())) {
    // An HLS segment re-reports the same track format for every sample. Nothing about the decoder,
    // the frame sink or the colour description changed, so do not republish it: the repeated colour
    // events used to flood the playback message queue and delay the stop message past its timeout.
    return;
  }
  if (mVideoEffectGraph != nullptr) {
    // The extractor reports the display rotation; applying it to the layout keeps a portrait clip
    // upright even when its coded dimensions are landscape.
    applyRotation();
  }
  if (videoColorInfoListener != nullptr) {
    videoColorInfoListener->onVideoColorInfoChanged(
      VideoColorInfo::fromMediaColorInfo(mInputFormat->getColorInfo()));
  }
  if (mFrameSink != nullptr) {
    mFrameSink->setInputFormat(mInputFormat);
  }
  if (mVideoDecoder == nullptr) {
    mWaitingForFirstSampleInFormat = true;
    maybeInitDecoder();
  } else if (drmSessionChanged || !canKeepCodec(oldFormat, mInputFormat)) {
    // The codec configuration really changed: the samples that follow need the new format.
    mWaitingForFirstSampleInFormat = true;
    if (mDecoderReceivedBuffers) {
      // Signal end of stream and wait for any final output buffers before
      // re-initialization.
      mDecoderReinitializationState = kReinitializationStateSignalEndOfStream;
    } else {
      // There aren't any final output buffers, so release the decoder
      // immediately.
      releaseDecoder();
      maybeInitDecoder();
    }
  }
  oldFormat.reset();
}

void DecodeVideoRenderer::onQueueInputBuffer(const std::shared_ptr<AVPacketBuffer>& buffer) {
  if (!mPausedSeekPreviewActive) {
    return;
  }
  if (mPausedSeekFirstInputUs == Definitions::kTimeUnset) {
    // The seek target is expressed in the player's timeline, but a demuxer may rebase the samples
    // it reads after a seek (Matroska does, for example) and a decoder may rebase its output again.
    // Anchoring the target to the first queued sample plus the known keyframe-to-target distance
    // makes the comparison independent of both bases.
    mPausedSeekFirstInputUs = buffer->timeUs();
    if (mPausedSeekDecodeSpanUs != Definitions::kTimeUnset) {
      mPausedSeekTargetTimeUs = mPausedSeekFirstInputUs + mPausedSeekDecodeSpanUs;
    }
  }
}

void DecodeVideoRenderer::onProcessedOutputBuffer(int64_t presentationTimeUs) {
  mBuffersInCodecCount--;
}

bool DecodeVideoRenderer::shouldDropOutputBuffer(int64_t earlyUs) {
  // ExoPlayer drops a late buffer unless it may be the last one, which would leave the stream without
  // its final frame. A catch up window takes precedence: see isCatchingUp().
  return !isCatchingUp() && !mInputStreamEnded && isBufferLate(earlyUs);
}

bool DecodeVideoRenderer::shouldDropBuffersToKeyframe(int64_t earlyUs) {
  return !isCatchingUp() && !mInputStreamEnded && isBufferVeryLate(earlyUs);
}

bool DecodeVideoRenderer::shouldForceRenderOutputBuffer(
  int64_t earlyUs, int64_t elapsedSinceLastRenderUs) {
  // While catching up every late frame is rendered so that the picture reaches the playback position
  // again; in the steady state ExoPlayer renders a late frame at most every 100ms to avoid a frozen
  // picture.
  return isBufferLate(earlyUs)
         && (isCatchingUp() || elapsedSinceLastRenderUs > kForceRenderIntervalUs);
}

bool DecodeVideoRenderer::shouldForceRender(int64_t positionUs, int64_t earlyUs) {
  const auto shouldRenderFirstFrame =
    !mRenderedFirstFrameAfterEnable
      ? (getStatus() == Status::kStatusRendering || mMayRenderFirstFrameAfterEnableIfNotStarted)
      : !mRenderedFirstFrameAfterReset;
  const auto elapsedSinceLastRenderUs =
    SystemClock::CurrentTimeMillis() * Definitions::kMicrosPerMillisecond - mLastRenderTimeUs;
  return mJoiningDeadlineMs == Definitions::kTimeUnset
         && positionUs >= mOutputStreamOffsetUs
         && (shouldRenderFirstFrame || shouldForceRenderOutputBuffer(earlyUs, elapsedSinceLastRenderUs));
}

bool DecodeVideoRenderer::isCatchingUp() {
  if (mCatchUpDeadlineMs == Definitions::kTimeUnset) {
    return false;
  }
  if (SystemClock::CurrentTimeMillis() < mCatchUpDeadlineMs) {
    return true;
  }
  // The window expired: from now on a late frame means that rendering cannot keep up.
  mCatchUpDeadlineMs = Definitions::kTimeUnset;
  MINILOG_DEBUG("the catch up window expired, dropping late frames again");
  return false;
}

void DecodeVideoRenderer::beginCatchUp() {
  if (mCatchUpDeadlineMs != Definitions::kTimeUnset) {
    // Already catching up: the caller runs on every rendering iteration, so only the first one starts
    // (and reports) the window.
    return;
  }
  mCatchUpDeadlineMs = SystemClock::CurrentTimeMillis() + kCatchUpWindowMs;
  MINILOG_DEBUG("catching up for {}ms, late frames are rendered", kCatchUpWindowMs);
}

void DecodeVideoRenderer::skipOutputBuffer(std::shared_ptr<AVPixelBuffer> frameBuffer) {
  if (!frameBuffer) {
    return;
  }
  decoderCounters.skippedOutputBufferCount++;
  discardOutputBuffer(std::move(frameBuffer));
}

void DecodeVideoRenderer::discardOutputBuffer(std::shared_ptr<AVPixelBuffer> frameBuffer) {
  if (mVideoEffectGraph != nullptr) {
    // The sink owns the frame and its platform release path; the renderer must not release it twice.
    if (mFrameSink != nullptr) {
      mFrameSink->discard(std::move(frameBuffer));
    } else if (mVideoDecoder != nullptr) {
      mVideoDecoder->releaseOutputBuffer(std::move(frameBuffer), false);
    } else if (frameBuffer != nullptr) {
      frameBuffer->release();
    }
    return;
  }

  auto bufferMode = RenderType::RENDER_TYPE_NONE;
  if (frameBuffer->getFormat() == PixelFormat::kFormatSurface) {
    bufferMode = RenderType::RENDER_FORMAT_SURFACE;
  } else {
    bufferMode = RenderType::RENDER_FORMAT_YUV;
  }
  auto renderSurface = (bufferMode == RenderType::RENDER_FORMAT_SURFACE) && (mSurface != nullptr);
  if (!renderSurface) {
    if (mVideoDecoder) {
      mVideoDecoder->releaseOutputBuffer(frameBuffer, false);
    } else {
      frameBuffer->release();
    }
  } else {
    if (mVideoDecoder) {
      mVideoDecoder->releaseOutputBuffer(frameBuffer, false);
    } else {
      frameBuffer->release();
    }
  }
}

bool DecodeVideoRenderer::maybeDropBuffersToKeyframe(int64_t positionUs) {
  int droppedSourceBufferCount = skipSource(positionUs);
  if (droppedSourceBufferCount == 0) {
    return false;
  }
  MINILOG_DEBUG("dropping {} source buffers to catch up at {}us", droppedSourceBufferCount,
    positionUs);
  decoderCounters.droppedToKeyframeCount++;
  // We dropped some buffers to catch up, so update the decoder counters and
  // flush the decoder, which releases all pending buffers buffers including the
  // current output buffer.
  updateDroppedBufferCounters(mBuffersInCodecCount + droppedSourceBufferCount);
  if (mOutputBuffer) {
    discardOutputBuffer(std::move(mOutputBuffer));
    mOutputBuffer = nullptr;
  }
  flushDecoder();
  return true;
}

void DecodeVideoRenderer::updateDroppedBufferCounters(int droppedBufferCount) {
  decoderCounters.droppedBufferCount += droppedBufferCount;
  mDroppedFrames += droppedBufferCount;
  mConsecutiveDroppedFrameCount += droppedBufferCount;
  // The counter is atomic (the statistics panel reads it from the application thread); keep the
  // maximum explicit instead of assigning a std::max result.
  if (mConsecutiveDroppedFrameCount >
      decoderCounters.maxConsecutiveDroppedBufferCount.load(std::memory_order_relaxed)) {
    decoderCounters.maxConsecutiveDroppedBufferCount.store(mConsecutiveDroppedFrameCount,
      std::memory_order_relaxed);
  }
  if (mMaxDroppedFramesToNotify > 0 &&
      mDroppedFrames >= mMaxDroppedFramesToNotify) {
    maybeNotifyDroppedFrames();
  }
}

void DecodeVideoRenderer::renderOutputBuffer(std::shared_ptr<AVPixelBuffer> frameBuffer,
  int64_t presentationTimeUs,
  const std::shared_ptr<MediaFormat>& mediaFormat) {
  if (mFrameMetadataListener != nullptr) {
    mFrameMetadataListener->onVideoFrameAboutToBeRendered(
      presentationTimeUs, SystemClock::CurrentTimeNanos(), mediaFormat);
  }
  mLastRenderTimeUs = SystemClock::CurrentTimeMillis() * Definitions::kMicrosPerMillisecond;

  if (mVideoEffectGraph != nullptr) {
    if (frameBuffer == nullptr) {
      updateDroppedBufferCounters(1);
      return;
    }
    if (mFrameSink == nullptr) {
      updateDroppedBufferCounters(1);
      if (mVideoDecoder != nullptr) {
        mVideoDecoder->releaseOutputBuffer(std::move(frameBuffer), false);
      } else {
        frameBuffer->release();
      }
      return;
    }

    const int width = frameBuffer->width();
    const int height = frameBuffer->height();
    const int64_t mediaPositionUs = presentationTimeUs + mOutputStreamOffsetUs;
    // The sink owns the frame from here: it releases it, or keeps it alive until the platform input
    // has sampled it. The renderer never releases it a second time.
    const bool submitted = mFrameSink->submit(std::move(frameBuffer), mediaPositionUs);
    if (!submitted) {
      updateDroppedBufferCounters(1);
    } else {
      mConsecutiveDroppedFrameCount = 0;
      decoderCounters.renderedOutputBufferCount++;
      mLastRenderedTimeUs = mediaPositionUs;
      mVideoEffectGraph->setPositionUs(mediaPositionUs);
      maybeNotifyRenderedFirstFrame();
    }
    // A surface ticket may not carry a size; the decoder's format reports it separately.
    if (width > 0 && height > 0) {
      maybeNotifyVideoSizeChanged(width, height);
    }
    return;
  }

  auto bufferMode = RenderType::RENDER_TYPE_NONE;
  if (frameBuffer->getFormat() == PixelFormat::kFormatSurface) {
    bufferMode = RenderType::RENDER_FORMAT_SURFACE;
  } else {
    bufferMode = RenderType::RENDER_FORMAT_YUV;
  }
  const bool renderSurface =
    (bufferMode == RenderType::RENDER_FORMAT_SURFACE) && (mSurface != nullptr);
  if (!renderSurface) {
    // The effect graph is the only presentation path for CPU frames; without a graph the frame
    // has nowhere to go.
    updateDroppedBufferCounters(1);
    frameBuffer->addFlag(AVBufferFlags::kDiscard);
    mVideoDecoder->releaseOutputBuffer(std::move(frameBuffer), false);
    MINILOG_DEBUG("skip video frame: render surface: {}, surface is null: {}",
      renderSurface, (mSurface == nullptr));
  } else {
    maybeNotifyVideoSizeChanged(frameBuffer->width(), frameBuffer->height());
    mVideoDecoder->releaseOutputBuffer(std::move(frameBuffer), true);
    mConsecutiveDroppedFrameCount = 0;
    decoderCounters.renderedOutputBufferCount++;
    // Stored without the stream offset so that it can be compared with the playback position.
    mLastRenderedTimeUs = presentationTimeUs + mOutputStreamOffsetUs;
    maybeNotifyRenderedFirstFrame();
  }
}

void DecodeVideoRenderer::setVideoFrameReleaseSampler(std::shared_ptr<VsyncSampler> sampler) {
  if (mFrameReleaseHelper != nullptr) mFrameReleaseHelper->setVsyncSampler(std::move(sampler));
}

void DecodeVideoRenderer::setOutputSurface(const std::shared_ptr<VideoSurface>& surface) {
  if (mVideoEffectGraph != nullptr) {
    // Presentation belongs to the graph's output node; the decoder surface comes from the effect
    // input, so an output rebind must not touch it.
    return;
  }
  if (mSurface != surface) {
    mSurface = surface;
    if (mSurface != nullptr) {
      mRenderType = RenderType::RENDER_FORMAT_SURFACE;
      if (mVideoDecoder != nullptr) {
        setVideoRenderMode(mRenderType);
        releaseDecoder();
        maybeInitDecoder();
      }
      onOutputChanged();
    } else {
      // The output has been removed. We leave the outputMode of the underlying
      // decoder unchanged in anticipation that a subsequent output will likely
      // be of the same type.
      mRenderType = RenderType::RENDER_TYPE_NONE;
      onOutputRemoved();
    }
  } else if (surface != nullptr) {
    // The output is unchanged and non-null.
    onOutputReset();
  }
}

std::unique_ptr<VideoDecoder>
DecodeVideoRenderer::createDecoder(const std::shared_ptr<MediaFormat>& inputFormat) {
  if (inputFormat == nullptr || !inputFormat->isVideo()) {
    return nullptr;
  }

  // In effect mode the sink owns the decoder surface; otherwise the legacy surface is used.
  const std::shared_ptr<VideoSurface> decoderSurface =
    mVideoEffectGraph != nullptr ? mEffectDecoderSurface : mSurface;

  // If we render to a surface, we should wait for the surface to be prepared before creating the
  // decoder.
  if (decoderSurface != nullptr && !decoderSurface->isValid()) {
    MINILOG_DEBUG("Waiting for the Surface prepared....");
    return nullptr;
  }

  // The sink may ask for a decoder output layout (Apple's IOSurface input wants NV12 on Metal or one
  // BGRA texture on OpenGL). The preference travels in the format, so the decoder API and the player
  // API stay unchanged.
  std::shared_ptr<MediaFormat> decoderFormat = inputFormat;
  if (mFrameSink != nullptr) {
    if (mVideoEffectGraph != nullptr) {
      const auto engine = mVideoEffectGraph->engine();
      if (engine != nullptr) {
        mFrameSink->setEngineBackend(engine->backend());
      }
    }
    const auto requested = mFrameSink->processFormat();
    if (requested != PixelFormat::kFormatInvalid) {
      decoderFormat = inputFormat->buildUpon();
      decoderFormat->setProcessFormat(requested);
    }
  }

  auto videoCodecType = inputFormat->getVideoCodecType();
  auto manufacturer = CodecUtils::getVideoCodecManufacturer(inputFormat->getMimeType(), false);
  // The media engine's video factory wraps the built-in decoders and the optional FFmpeg software
  // backend; going through it is what lets a codec the platform cannot open use FFmpeg instead.
  auto& mediaEngine = MediaEngine::getInstance();
  const auto& videoCodecFactory = mediaEngine.getVideoCodecFactory();
  const bool secure = mDrmSession != nullptr &&
                      mDrmSession->requiresSecureDecoder(inputFormat->getMimeType());

  auto decoder = videoCodecFactory != nullptr
                   ? videoCodecFactory->createVideoDecoder(videoCodecType, manufacturer, secure)
                   : CreateBuiltinVideoCodecFactory()->createVideoDecoder(
                     videoCodecType, manufacturer, secure);
  if (secure && decoder == nullptr) {
    MINILOG_ERROR("no protected decoder is available for {}", inputFormat->getMimeType());
    return nullptr;
  }
  if (decoder != nullptr) {
    if (!decoder->configure(decoderFormat, decoderSurface,
      mDrmSession != nullptr ? mDrmSession->getCryptoConfig() : nullptr)) {
      MINILOG_ERROR("the decoder rejected the format or its crypto configuration");
      return nullptr;
    }
    decoder->start();
    // A container may omit its colour metadata while the decoder's codec configuration carries it.
    // Report the output format's colour after configuration so the player does not stay on the empty
    // input format; the frame sink sees the same colour on each decoded frame.
    if (videoColorInfoListener != nullptr && decoder->getOutputFormat() != nullptr) {
      videoColorInfoListener->onVideoColorInfoChanged(
        VideoColorInfo::fromMediaColorInfo(decoder->getOutputFormat()->getColorInfo()));
    }
  }

  return decoder;
}

void DecodeVideoRenderer::maybeInitDecoder() {
  if (mVideoDecoder != nullptr) {
    return;
  }

  int64_t decoderInitializingTimestamp = SystemClock::CurrentTimeMillis();
  mVideoDecoder = createDecoder(mInputFormat);
  if (mVideoDecoder != nullptr) {
    setVideoRenderMode(mRenderType);
    int64_t decoderInitializedTimestamp = SystemClock::CurrentTimeMillis();
    onDecoderInitialized(mVideoDecoder->getName(), decoderInitializedTimestamp,
      decoderInitializedTimestamp - decoderInitializingTimestamp);
    decoderCounters.decoderInitCount++;
    publishDecoderInfo();
  }
}

void DecodeVideoRenderer::publishDecoderInfo() {
  const char* name = mVideoDecoder != nullptr ? mVideoDecoder->getName() : nullptr;
  const bool hardware = mVideoDecoder != nullptr && mVideoDecoder->isHardwareAccelerated();
  {
    const std::lock_guard<std::mutex> lock(mDecoderInfoMutex);
    mDecoderName = name != nullptr ? name : std::string();
  }
  mDecoderHardware.store(hardware, std::memory_order_relaxed);
}

VideoRendererStats DecodeVideoRenderer::getVideoRendererStats() const {
  VideoRendererStats stats;
  {
    const std::lock_guard<std::mutex> lock(mDecoderInfoMutex);
    stats.decoderName = mDecoderName;
  }
  stats.hardwareAccelerated = mDecoderHardware.load(std::memory_order_relaxed);
  stats.decoderInitCount = decoderCounters.decoderInitCount.load(std::memory_order_relaxed);
  stats.decoderReleaseCount = decoderCounters.decoderReleaseCount.load(std::memory_order_relaxed);
  stats.inputBufferCount = decoderCounters.inputBufferCount.load(std::memory_order_relaxed);
  stats.renderedOutputBufferCount =
    decoderCounters.renderedOutputBufferCount.load(std::memory_order_relaxed);
  stats.skippedOutputBufferCount =
    decoderCounters.skippedOutputBufferCount.load(std::memory_order_relaxed);
  stats.droppedBufferCount = decoderCounters.droppedBufferCount.load(std::memory_order_relaxed);
  stats.maxConsecutiveDroppedBufferCount =
    decoderCounters.maxConsecutiveDroppedBufferCount.load(std::memory_order_relaxed);
  stats.droppedToKeyframeCount = decoderCounters.droppedToKeyframeCount.load(std::memory_order_relaxed);
  stats.totalVideoFrameProcessingOffsetUs =
    decoderCounters.totalVideoFrameProcessingOffsetUs.load(std::memory_order_relaxed);
  stats.videoFrameProcessingOffsetCount =
    decoderCounters.videoFrameProcessingOffsetCount.load(std::memory_order_relaxed);
  return stats;
}

bool DecodeVideoRenderer::feedInputBuffer() {
  if (mVideoDecoder == nullptr ||
      mDecoderReinitializationState == kReinitializationStateWaitEndOfStream ||
      mInputStreamEnded) {
    // We need to reinitialize the decoder or the input stream has ended.
    return false;
  }

  // receives new input buffer
  if (mInputBuffer == nullptr) {
    mInputBuffer = mVideoDecoder->dequeueInputBuffer();
    if (mInputBuffer == nullptr) {
      return false;
    }
  }

  if (mDecoderReinitializationState == kReinitializationStateSignalEndOfStream) {
    mInputBuffer->clear();
    mInputBuffer->setFlags(AVBufferFlags::kEndOfStream);
    mVideoDecoder->queueInputBuffer(mInputBuffer);
    mInputBuffer = nullptr;
    mDecoderReinitializationState = kReinitializationStateWaitEndOfStream;
    return false;
  }

  auto& formatHolder = getFormatHolder();
  switch (readSource(formatHolder, mInputBuffer.get(), false)) {
    case ReadDataResult::kResultNothingRead: {
      return false;
    }
    case ReadDataResult::kResultFormatRead: {
      onInputFormatChanged(formatHolder);
      return true;
    }
    case ReadDataResult::kResultBufferRead: {
      if (mInputBuffer->isEndOfStream()) {
        mInputStreamEnded = true;
        mVideoDecoder->queueInputBuffer(std::move(mInputBuffer));
        mInputBuffer = nullptr;
        return false;
      }
      if (mWaitingForFirstSampleInFormat) {
        mFormatQueue->add(mInputBuffer->timeUs(), mInputFormat);
        mWaitingForFirstSampleInFormat = false;
      }
      onQueueInputBuffer(mInputBuffer);
      const auto cryptoInfo = mInputBuffer->cryptoInfo();
      if (cryptoInfo != nullptr) {
        mVideoDecoder->queueSecureInputBuffer(std::move(mInputBuffer), cryptoInfo);
      } else {
        mVideoDecoder->queueInputBuffer(std::move(mInputBuffer));
      }
      mBuffersInCodecCount++;
      mDecoderReceivedBuffers = true;
      decoderCounters.inputBufferCount++;
      mInputBuffer = nullptr;
      return true;
    }
    default: {
      MINILOG_ERROR("Unknown read source result");
    }
  }
  return false;
}

bool DecodeVideoRenderer::drainOutputBuffer(int64_t positionUs, int64_t elapsedRealtimeUs) {
  if (mOutputBuffer == nullptr) {
    mOutputBuffer = mVideoDecoder->dequeueOutputBuffer();
    if (mOutputBuffer == nullptr) {
      // The decoder has nothing to give while the playback position runs ahead of the last rendered
      // frame: the pipeline stalled rather than being too slow, so the frames that arrive once it
      // resumes are late and would all be dropped. Catch up instead.
      if (mLastRenderedTimeUs != Definitions::kTimeUnset
          && positionUs - mLastRenderedTimeUs > kStallThresholdUs) {
        beginCatchUp();
      }
      return false;
    }
    decoderCounters.skippedOutputBufferCount += mOutputBuffer->skippedOutputBufferCount;
    mBuffersInCodecCount -= mOutputBuffer->skippedOutputBufferCount;
  }

  // handle end of stream
  if (mOutputBuffer->isEndOfStream()) {
    mOutputBuffer->release();
    mOutputBuffer = nullptr;
    if (mDecoderReinitializationState == kReinitializationStateWaitEndOfStream) {
      // We're waiting to re-initialize the decoder, and have now processed all
      // final buffers.
      releaseDecoder();
      maybeInitDecoder();
    } else {
      mOutputStreamEnded = true;
    }
    return false;
  }

  auto timeUs = mOutputBuffer->timeUs();
  bool processedOutputBuffer = processOutputBuffer(positionUs, elapsedRealtimeUs);
  if (processedOutputBuffer) {
    onProcessedOutputBuffer(timeUs);
    mOutputBuffer.reset();
  }
  return processedOutputBuffer;
}

bool DecodeVideoRenderer::processOutputBuffer(int64_t positionUs, int64_t elapsedRealtimeUs) {
  if (initialPositionUs == Definitions::kTimeUnset) {
    initialPositionUs = positionUs;
  }

  // Paused seek preview: show the nearest keyframe at once, decode through the group of pictures
  // without painting it, then replace the keyframe with the exact frame at the target.
  if (mPausedSeekPreviewActive) {
    const int64_t bufferPresentationTimeUs = mOutputBuffer->timeUs();
    const int64_t presentationTimeUs = bufferPresentationTimeUs - mOutputStreamOffsetUs;
    auto format = mFormatQueue->pollFloor(presentationTimeUs);
    if (format != nullptr) {
      mOutputFormat = std::move(format);
    }
    const bool firstPicture = !mPausedSeekKeyframeRendered;
    // Compare against the target expressed in the decoder's own timestamp base when the seek path
    // supplied the keyframe-to-target distance. The raw reset position is the fallback for a decoder
    // that preserves the timeline timestamps; the discard flag is the last resort because not every
    // decoder propagates the sample flag to its output buffer.
    const bool reachesTarget = mPausedSeekTargetTimeUs != Definitions::kTimeUnset
                                 ? bufferPresentationTimeUs >= mPausedSeekTargetTimeUs
                                 : (bufferPresentationTimeUs >= positionUs || !mOutputBuffer->isDiscard());
    if (firstPicture || (!mPausedSeekTargetRendered && reachesTarget)) {
      mPausedSeekKeyframeRendered = true;
      if (reachesTarget) {
        mPausedSeekTargetRendered = true;
      }
      // A demuxer that rebases the samples it reads after a seek also rebases the picture's media
      // position. Restore it from the reset target so the sink, the effect graph, subtitles and the
      // preview all see the timeline the application asked for.
      const int64_t mediaOffsetUs = mPausedSeekTargetTimeUs != Definitions::kTimeUnset
                                      ? positionUs - mPausedSeekTargetTimeUs
                                      : 0;
      renderOutputBuffer(std::move(mOutputBuffer), presentationTimeUs + mediaOffsetUs, mOutputFormat);
      mOutputBuffer = nullptr;
      return true;
    }
    // A picture between the keyframe and the target: it still has to be decoded (the target depends
    // on it) but presenting it would look like fast-forwarding while the pointer is still.
    discardOutputBuffer(std::move(mOutputBuffer));
    mOutputBuffer = nullptr;
    return true;
  }

  // A pull-model sink (Android SurfaceTexture) has already put the frame in front of its consumer.
  // Holding the decoder buffer for the renderer clock starves the producer, so it is handed over
  // immediately and the sink decides what to release.
  if (mVideoEffectGraph != nullptr && mFrameSink != nullptr && mFrameSink->isPullModel() &&
      mOutputBuffer != nullptr) {
    const int64_t presentationTimeUs = mOutputBuffer->timeUs() - mOutputStreamOffsetUs;
    renderOutputBuffer(std::move(mOutputBuffer), presentationTimeUs, mOutputFormat);
    mOutputBuffer = nullptr;
    return true;
  }

  if (mOutputBuffer->isDiscard()) {
    skipOutputBuffer(std::move(mOutputBuffer));
    mOutputBuffer = nullptr;
    return true;
  }

  int64_t earlyUs = mOutputBuffer->timeUs() - positionUs;
  if (isStreamFinal() && getStreamEndPositionUs() != Definitions::kTimeUnset) {
    // The final stream ends at a boundary the source will not signal with an end-of-stream sample:
    // its last frame may reach the renderer after the clock passed that boundary, so it is rendered
    // instead of being dropped as late. ExoPlayer drains the tail of a final stream the same way.
    earlyUs = 0;
  }
  if (!hasOutput()) {
    // Skip frames in sync with playback, so we'll be at the right frame if the mode changes.
    if (isBufferLate(earlyUs)) {
      skipOutputBuffer(std::move(mOutputBuffer));
      mOutputBuffer = nullptr;
      return true;
    }
    MINILOG_DEBUG("hasOutput() is false, surface is null ? {}", (mSurface == nullptr));
    return false;
  }

  int64_t bufferPresentationTimeUs = mOutputBuffer->timeUs();
  int64_t presentationTimeUs = bufferPresentationTimeUs - mOutputStreamOffsetUs;
  auto format = mFormatQueue->pollFloor(presentationTimeUs);
  if (format != nullptr) {
    mOutputFormat = std::move(format);
  }

  // processOutputBuffer() runs once per playback loop while the buffer waits for its release
  // time, so the frame index and duration belong to the output buffer, not to this call. Reusing
  // them is also what makes the helper's repeated refinement of the same frame meaningful.
  if (bufferPresentationTimeUs != mLastFramePresentationUs) {
    mCurrentFrameIndex = mFrameIndex++;
    int64_t durationNs = VideoFrameReleaseHelper::kTimeUnset;
    if (mInputFormat != nullptr && mInputFormat->getFrameRate() > 0) {
      durationNs = 1'000'000'000 / mInputFormat->getFrameRate();
    } else if (mLastFramePresentationUs != -1 &&
               bufferPresentationTimeUs > mLastFramePresentationUs) {
      durationNs = (bufferPresentationTimeUs - mLastFramePresentationUs) * 1000;
    }
    mCurrentFrameDurationNs = durationNs;
    mLastFramePresentationUs = bufferPresentationTimeUs;
  }
  const int64_t frameIndex = mCurrentFrameIndex;
  const int64_t frameDurationNs = mCurrentFrameDurationNs;

  int64_t elapsedRealtimeNowUs =
    SystemClock::CurrentTimeMillis() * Definitions::kMicrosPerMillisecond;
  int64_t elapsedSinceLastRenderUs = elapsedRealtimeNowUs - mLastRenderTimeUs;
  bool isStarted = (getStatus() == Status::kStatusRendering);

  // The renderer is in sync again, so a late frame from now on means that rendering cannot keep up.
  if (!isBufferLate(earlyUs)) {
    if (mCatchUpDeadlineMs != Definitions::kTimeUnset) {
      MINILOG_DEBUG("the renderer caught up with the playback position");
    }
    mCatchUpDeadlineMs = Definitions::kTimeUnset;
  }

  // Don't force output until we joined and the position reached the current stream.
  if (shouldForceRender(positionUs, earlyUs)) {
    renderOutputBuffer(std::move(mOutputBuffer), presentationTimeUs, mOutputFormat);
    mOutputBuffer = nullptr;
    return true;
  }

  if (!isStarted || initialPositionUs == positionUs) {
    return false;
  }

  // ExoPlayer's VideoFrameReleaseHelper equivalent: smooth the release timestamp over the frame
  // cadence, then snap it to the display VSync. The adjusted early time drives the same drop and
  // scheduling checks below, so a frame is handed to the graph just before the refresh that will
  // show it instead of at an arbitrary point in the refresh interval.
  if (mFrameReleaseHelper != nullptr) {
    const int64_t systemTimeNs = SystemClock::CurrentTimeNanos();
    const int64_t adjustedReleaseTimeNs = mFrameReleaseHelper->adjustReleaseTime(
      systemTimeNs + earlyUs * 1000, bufferPresentationTimeUs, frameDurationNs, frameIndex);
    earlyUs = (adjustedReleaseTimeNs - systemTimeNs) / 1000;
  }

  if (shouldDropBuffersToKeyframe(earlyUs) && maybeDropBuffersToKeyframe(positionUs)) {
    return false;
  } else if (shouldDropOutputBuffer(earlyUs)) {
    updateDroppedBufferCounters(1);
    discardOutputBuffer(std::move(mOutputBuffer));
    mOutputBuffer = nullptr;
    return true;
  }

  if (earlyUs < kMaxEarlyUsToRender) {
    renderOutputBuffer(std::move(mOutputBuffer), presentationTimeUs, mOutputFormat);
    mOutputBuffer = nullptr;
    return true;
  }

  // We're either not playing, or it's not time to render the frame yet.
  return false;
}

void DecodeVideoRenderer::onOutputChanged() {
  // If we know the video size, report it again immediately.
  maybeRenotifyVideoSizeChanged();
  // We haven't rendered to the new output yet.
  clearRenderedFirstFrame();
  if (getStatus() == Status::kStatusRendering) {
    setJoiningDeadlineMs();
  }
}

void DecodeVideoRenderer::onOutputRemoved() {
  clearReportedVideoSize();
  clearRenderedFirstFrame();
}

void DecodeVideoRenderer::onOutputReset() {
  // The output is unchanged and non-null. If we know the video size and/or have
  // already rendered to the output, report these again immediately.
  maybeRenotifyVideoSizeChanged();
  maybeRenotifyRenderedFirstFrame();
}

void DecodeVideoRenderer::setJoiningDeadlineMs() {
  mJoiningDeadlineMs = mAllowedJoiningTimeMs > 0
                         ? (SystemClock::CurrentTimeMillis() + mAllowedJoiningTimeMs)
                         : Definitions::kTimeUnset;
}

void DecodeVideoRenderer::clearRenderedFirstFrame() {
  mRenderedFirstFrameAfterReset = false;
}

void DecodeVideoRenderer::maybeNotifyRenderedFirstFrame() {
  mRenderedFirstFrameAfterEnable = true;
  if (!mRenderedFirstFrameAfterReset) {
    mRenderedFirstFrameAfterReset = true;
    //        eventDispatcher->renderedFirstFrame(surface);
    MINILOG_DEBUG("render first frame");
  }
}

void DecodeVideoRenderer::maybeRenotifyRenderedFirstFrame() {
  //    if (mRenderedFirstFrameAfterReset) {
  //        eventDispatcher->renderedFirstFrame(surface);
  //    }
}

void DecodeVideoRenderer::setVideoSizeListener(const std::shared_ptr<VideoSizeListener>& listener) {
  videoSizeListener = listener;
  // The renderer reports the size only when it changes, so a new listener is told the size that is
  // already known.
  if (listener != nullptr) {
    maybeRenotifyVideoSizeChanged();
  }
}

void DecodeVideoRenderer::setVideoColorInfoListener(const std::shared_ptr<VideoColorInfoListener>& listener) {
  videoColorInfoListener = listener;
  if (listener != nullptr && mInputFormat != nullptr) {
    listener->onVideoColorInfoChanged(
      VideoColorInfo::fromMediaColorInfo(mInputFormat->getColorInfo()));
  }
}

void DecodeVideoRenderer::clearReportedVideoSize() {
  mReportedWidth = Definitions::kInvalidValue;
  mReportedHeight = Definitions::kInvalidValue;
}

void DecodeVideoRenderer::maybeNotifyVideoSizeChanged(int width, int height) {
  if (mReportedWidth != width || mReportedHeight != height) {
    mReportedWidth = width;
    mReportedHeight = height;
    if (videoSizeListener != nullptr) {
      videoSizeListener->onVideoSizeChanged(width, height);
    }
  }
}

void DecodeVideoRenderer::maybeRenotifyVideoSizeChanged() {
  if (mReportedWidth != Definitions::kInvalidValue ||
      mReportedHeight != Definitions::kInvalidValue) {
    if (videoSizeListener != nullptr) {
      videoSizeListener->onVideoSizeChanged(mReportedWidth, mReportedHeight);
    }
  }
}

void DecodeVideoRenderer::maybeNotifyDroppedFrames() {
  if (mDroppedFrames > 0) {
    int64_t now = SystemClock::CurrentTimeMillis();
    //        int64_t elapsedMs = now - mDroppedFrameAccumulationStartTimeMs;
    //        eventDispatcher->droppedFrames(droppedFrames, elapsedMs);
    mDroppedFrames = 0;
    mDroppedFrameAccumulationStartTimeMs = now;
  }
}

bool DecodeVideoRenderer::isBufferLate(int64_t earlyUs) {
  // A buffer is late if it should have been presented more than 30ms ago.
  return earlyUs < kMinEarlyUsLateThreshold;
}

bool DecodeVideoRenderer::isBufferVeryLate(int64_t earlyUs) {
  // A buffer is very late if it should have been presented more than 500ms ago.
  return earlyUs < kMinEarlyUsVeryLateThreshold;
}

void DecodeVideoRenderer::setOperatingRate(float operatingRate) {
  Renderer::setOperatingRate(operatingRate);
  if (mFrameReleaseHelper != nullptr) mFrameReleaseHelper->setPlaybackSpeed(operatingRate);
}

} // namespace coral
