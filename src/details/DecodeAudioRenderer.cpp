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

#include "DecodeAudioRenderer.h"

#include "LoudnessNormalizer.h"

#include "TraceUtil.h"

#include <coral/audio/AudioTypes.h>
#include <coral/core/time/SystemClock.h>

#include <coral/codec/MediaCodecFactory.h>
#include <coral/media/Utilities.h>
#if defined(CORAL_SUPPORTS_FFMPEG)
#include <coral/ffcodec/FfmpegAudioCodecFactory.h>
#endif
#include <minilog/log.h>
#include <coral/utils/api_level.h>

#include <cstring>
#include <optional>

using namespace utils;

namespace coral {

namespace {

/**
 * Folds a multichannel frame into stereo with the ITU-R BS.775 coefficients.
 *
 * <p>The Windows sink is opened in shared-exclusive mode on the default device, which is stereo on
 * most PCs; handing it six channels fails to open and stalls playback. Folding here (rather than in
 * the decoder) keeps the deck's channel count visible in the statistics while the sink gets a format
 * it can actually play. LFE is folded at half gain so a loud effect channel does not clip the mix.
 */
std::shared_ptr<AVSampleBuffer> downmixToStereo(const std::shared_ptr<AVSampleBuffer>& buffer) {
  const AudioConfiguration config = buffer->getConfiguration();
  const uint8_t* samples = buffer->array();
  const size_t totalBytes = buffer->size();
  if (samples == nullptr || totalBytes == 0 || config.channelCount <= 2) return nullptr;
  const size_t bytesPerSample = MediaUtils::getBytesPerFrame(config.sampleFormat, 1);
  if (bytesPerSample == 0) return nullptr;
  const size_t bytesPerFrame = bytesPerSample * config.channelCount;
  const size_t frames = totalBytes / bytesPerFrame;
  if (frames == 0) return nullptr;

  auto mixed = std::make_shared<AVSampleBuffer>(
    AudioConfiguration(config.sampleRate, 2, config.sampleFormat));
  const uint32_t outBytes = static_cast<uint32_t>(frames * bytesPerSample * 2);
  mixed->init(buffer->timeUs(), outBytes);
  auto block = mixed->data();
  if (block == nullptr) return nullptr;
  std::memset(block->array(), 0, outBytes);

  // FL, FR, FC, LFE, BL, BR, SL, SR; extra channels are folded into both sides at a lower gain.
  constexpr float kCenter = 0.707f;
  constexpr float kSurround = 0.707f;
  constexpr float kLfe = 0.5f;
  constexpr float kExtra = 0.5f;
  const auto readSample = [&](const size_t frame, const uint32_t channel) {
    const uint8_t* sample = samples + frame * bytesPerFrame + channel * bytesPerSample;
    if (config.sampleFormat == AudioSampleFormat::kFloat) {
      return *reinterpret_cast<const float*>(sample);
    }
    if (config.sampleFormat == AudioSampleFormat::kInt16) {
      return static_cast<float>(*reinterpret_cast<const int16_t*>(sample)) / 32768.0f;
    }
    if (config.sampleFormat == AudioSampleFormat::kInt32) {
      return static_cast<float>(*reinterpret_cast<const int32_t*>(sample)) / 2147483648.0f;
    }
    return 0.0f;
  };
  const auto writeSample = [&](uint8_t* destination, const float value) {
    const float clamped = std::clamp(value, -1.0f, 1.0f);
    if (config.sampleFormat == AudioSampleFormat::kFloat) {
      *reinterpret_cast<float*>(destination) = clamped;
    } else if (config.sampleFormat == AudioSampleFormat::kInt16) {
      *reinterpret_cast<int16_t*>(destination) = static_cast<int16_t>(clamped * 32767.0f);
    } else if (config.sampleFormat == AudioSampleFormat::kInt32) {
      *reinterpret_cast<int32_t*>(destination) = static_cast<int32_t>(clamped * 2147483647.0f);
    }
  };

  const uint32_t channels = config.channelCount;
  for (size_t frame = 0; frame < frames; ++frame) {
    float left = 0.0f;
    float right = 0.0f;
    for (uint32_t channel = 0; channel < channels; ++channel) {
      const float sample = readSample(frame, channel);
      switch (channel) {
        case 0: left += sample; break;
        case 1: right += sample; break;
        case 2: left += sample * kCenter; right += sample * kCenter; break;
        case 3: left += sample * kLfe; right += sample * kLfe; break;
        case 4: left += sample * kSurround; break;
        case 5: right += sample * kSurround; break;
        case 6: left += sample * kSurround; break;
        case 7: right += sample * kSurround; break;
        default: left += sample * kExtra; right += sample * kExtra; break;
      }
    }
    uint8_t* destination = block->array() + frame * bytesPerSample * 2;
    writeSample(destination, left);
    writeSample(destination + bytesPerSample, right);
  }
  return mixed;
}

} // namespace

DecodeAudioRenderer::DecodeAudioRenderer()
  : DecodeAudioRenderer(AudioOutputSink::CreateOutput()) {
}

DecodeAudioRenderer::DecodeAudioRenderer(const std::string& deviceId)
  : DecodeAudioRenderer(AudioOutputSink::CreateOutput(deviceId)) {
}

DecodeAudioRenderer::DecodeAudioRenderer(const std::shared_ptr<AudioOutputSink>& audioOutput) noexcept
  : BaseRenderer(MediaType::kMediaTypeAudio),
    renderTimeLimitMs(Definitions::kTimeUnset),
    audioSink(audioOutput),
    wakeupListener(nullptr),
    encoderDelay(0),
    encoderPadding(0),
    decoderReinitializationState(kReinitializationStateNone),
    decoderReceivedBuffers(false),
    audioTrackNeedsConfigure(true),
    currentPositionUs(0),
    discardUntilUs(Definitions::kTimeUnset),
    allowFirstBufferPositionDiscontinuity(false),
    allowPositionDiscontinuity(false),
    inputStreamEnded(false),
    outputStreamEnded(false) {
  flagsOnlyBuffer = AVPacketBuffer::newFlagsOnlyInstance();
  audioSink->setListener(std::make_shared<OutputSinkListener>(*this));
}

DecodeAudioRenderer::~DecodeAudioRenderer() {
  if (audioSink) {
    audioSink->release();
    audioSink->setListener(nullptr);
  }
  audioSink.reset();
}

void DecodeAudioRenderer::setWakeupListener(const std::shared_ptr<WakeupListener>& listener) {
  wakeupListener = listener;
}

SelectionCapabilities::Capabilities
DecodeAudioRenderer::supportsFormat(const std::shared_ptr<MediaFormat>& format) {
  if (!format->isAudio()) {
    return SelectionCapabilities::create(FORMAT_UNSUPPORTED_TYPE);
  }
  auto formatSupport = supportsFormatInternal(format);
  if (formatSupport <= FORMAT_UNSUPPORTED_TYPE) {
    return SelectionCapabilities::create(formatSupport);
  }
  auto tunnelingSupport = api_level() >= 21 ? TUNNELING_SUPPORTED : TUNNELING_NOT_SUPPORTED;
  return SelectionCapabilities::create(formatSupport, ADAPTIVE_NOT_SEAMLESS, tunnelingSupport);
}

SelectionCapabilities::FormatSupport
DecodeAudioRenderer::supportsFormatInternal(const std::shared_ptr<MediaFormat>& format) {
  if (!format->isAudio()) {
    return FORMAT_UNSUPPORTED_TYPE;
  } else {
    return FORMAT_HANDLED;
  }
}

bool DecodeAudioRenderer::sinkSupportsFormat(const std::shared_ptr<MediaFormat>& format) {
  return audioSink->supportsFormat(format);
}

int DecodeAudioRenderer::getSinkFormatSupport(const std::shared_ptr<MediaFormat>& format) {
  return audioSink->getFormatSupport(format);
}

void DecodeAudioRenderer::render(int64_t positionUs, int64_t elapsedRealtimeUs) {
  if (outputStreamEnded) {
    audioSink->playToEndOfStream();
    return;
  }
  if (isStreamFinal() && getStreamEndPositionUs() != Definitions::kTimeUnset &&
      positionUs >= getStreamEndPositionUs()) {
    // A playlist transition moved reading on before the source delivered an EOS sample, so the
    // stream ends at the boundary the player gave us: let the sink drain and end the stream here.
    inputStreamEnded = true;
    processEndOfStream();
    return;
  }

  if (isStreamFinal() && inputStreamEnded == false && isSourceReady() == false) {
    // The old period's sample stream has no more data and will not deliver an end-of-stream sample
    // any more, because reading already moved on to the next period. Waiting for one would stop the
    // media clock and keep the renderer from ever reporting its end, which blocks gapless
    // transitions: end the stream here instead.
    inputStreamEnded = true;
    processEndOfStream();
    return;
  }

  if (isStreamFinal()) {
    // A boundary stream can stall before its end: the sink has data but stops advancing (underrun),
    // so neither the media clock nor the EOS sample ever arrives. Ending the stream after a short
    // stall is what lets the period transition finish instead of waiting forever.
    const int64_t nowMs = SystemClock::CurrentTimeMillis();
    if (lastRenderPositionUs == Definitions::kTimeUnset || positionUs != lastRenderPositionUs) {
      lastRenderPositionUs = positionUs;
      lastRenderAdvanceMs = nowMs;
    } else if (inputStreamEnded == false && nowMs - lastRenderAdvanceMs > 500) {
      MINILOG_INFO("the audio stream stalled at {}us before its end, ending it", positionUs);
      inputStreamEnded = true;
      processEndOfStream();
      return;
    }
  }

  // Try and read a format if we don't have one already.
  if (inputFormat == nullptr) {
    // We don't have a format yet, so try and read one.
    auto& formatHolder = getFormatHolder();
    auto result = readSource(formatHolder, flagsOnlyBuffer.get(), true);
    if (result == ReadDataResult::kResultFormatRead) {
      onInputFormatChanged(formatHolder);
    } else if (result == ReadDataResult::kResultBufferRead) {
      inputStreamEnded = true;
      processEndOfStream();
      return;
    } else {
      // We still don't have a format and can't make progress without one.
      return;
    }
  }

  // If we don't have a decoder yet, we need to instantiate one.
  maybeInitDecoder();

  if (decoder != nullptr) {
    TraceUtil::beginSection("drainAndFeed");
    auto renderStartTimeMs = SystemClock::CurrentTimeMillis();
    while (drainOutputBuffer() && shouldContinueRendering(renderStartTimeMs)) {
    }
    while (feedInputBuffer() && shouldContinueRendering(renderStartTimeMs)) {
    }
    TraceUtil::endSection();
  }
}

bool DecodeAudioRenderer::isReady() {
  // Without an open output stream this renderer cannot provide a meaningful media position. Keeping
  // it as the clock source leaves the player position at zero (for example on a guest with no audio
  // endpoint) and freezes video after its first frame; let the player's standalone clock drive.
  if (audioSink == nullptr || !audioSink->isOpen()) {
    // There is no output to underrun or drain. Reporting unready here keeps the whole player in
    // BUFFERING before video ever starts; the audio renderer is silent, not a reason to stall.
    return true;
  }
  // The sink consumes on the audio callback, not from render(), so both sides have to be reported:
  //
  //  * Audio to play: the queue holds frames, or the stream can supply them. When the queue runs dry
  //    the player has to know, so that it waits for data instead of playing an empty queue (the
  //    device would underrun and the frames would stutter).
  //  * Room to take more: the queue can be filled. Without this the renderer looks unready whenever
  //    the queue is full and the stream is momentarily empty, the player falls back to buffering and
  //    stops the renderers -- and a stopped renderer never feeds the queue, so the queue stays empty
  //    and the player stays stuck in buffering at an arbitrary position.
  //
  // Once the input has ended there is nothing left to feed: only the queue matters, so that it can
  // drain and the player can reach the end of the stream.
  if (inputStreamEnded) {
    return audioSink->hasPendingData();
  }
  return audioSink->hasPendingData()
         || audioSink->hasCapacityForNextBuffer()
         || (inputFormat != nullptr && (isSourceReady() || outputBuffer != nullptr));
}

bool DecodeAudioRenderer::isEnded() {
  // The platform sink is not required to implement an explicit "ended" state: once the input stream
  // ended and the sink holds no pending data, everything has been played and the renderer is done.
  // A boundary stream additionally ends without waiting for the sink, because a stalled sink (the
  // clock that drives the transition) would otherwise keep the renderer alive forever.
  if (!outputStreamEnded) {
    return false;
  }
  return isStreamFinal() || audioSink->isEnded() || !audioSink->hasPendingData();
}

MediaClock* DecodeAudioRenderer::getMediaClock() {
  return this;
}

bool DecodeAudioRenderer::hasUsableClock() const {
  return audioSink != nullptr && audioSink->isOpen();
}

int64_t DecodeAudioRenderer::getPositionUs() {
  if (getStatus() == Status::kStatusRendering) {
    updateCurrentPosition();
  }
  return currentPositionUs;
}

void DecodeAudioRenderer::setPlaybackParameters(const Parameters& playbackParameters) {
  if (mParameters != playbackParameters) {
    mParameters = playbackParameters;
    audioSink->setPitch(playbackParameters.pitch);
    audioSink->setRate(playbackParameters.speed);
  }
}

void DecodeAudioRenderer::setVolume(float volume) {
  audioSink->setVolume(volume);
}

void DecodeAudioRenderer::setEqualizerBandGains(std::vector<float> gainsDb) {
  equalizerGainsDb = std::move(gainsDb);
  reconfigureEqualizer();
}

void DecodeAudioRenderer::setBalance(const float balance) {
  mBalance.store(std::clamp(balance, -1.0f, 1.0f), std::memory_order_relaxed);
  MINILOG_DEBUG("audio balance set to {:.2f}", mBalance.load(std::memory_order_relaxed));
}

void DecodeAudioRenderer::setLoudnessNormalizationEnabled(const bool enabled) {
  loudnessNormalizationEnabled = enabled;
  if (enabled) {
    reconfigureLoudnessNormalization();
  } else {
    loudnessNormalizer.reset();
  }
  MINILOG_INFO("audio loudness normalization {}", enabled ? "enabled" : "disabled");
}

void DecodeAudioRenderer::reconfigureLoudnessNormalization() {
  if (!loudnessNormalizationEnabled) {
    return;
  }
  if (sinkSampleRate <= 0 || sinkChannelCount <= 0 ||
      sinkSampleFormat == AudioSampleFormat::kInvalid) {
    return;
  }
  if (lastLoudnessLogMs == 0) {
    lastLoudnessLogMs = SystemClock::CurrentTimeMillis();
  }
  if (loudnessNormalizer == nullptr) {
    loudnessNormalizer = std::make_unique<LoudnessNormalizer>();
  }
  loudnessNormalizer->configure(sinkSampleRate, sinkChannelCount, sinkSampleFormat);
  loudnessNormalizer->setEnabled(true);
  MINILOG_INFO("audio loudness normalization configured: rate={} channels={} format={} target={:.1f}",
    sinkSampleRate, sinkChannelCount, static_cast<int>(sinkSampleFormat),
    static_cast<double>(loudnessNormalizer->targetLufs()));
}

void DecodeAudioRenderer::reconfigureEqualizer() {
  if (sinkSampleRate <= 0 || sinkChannelCount <= 0 ||
      sinkSampleFormat == AudioSampleFormat::kInvalid) {
    // The format is not configured yet: keep the gains and build the filter from the configure path.
    return;
  }
  if (equalizer == nullptr) {
    equalizer = std::make_unique<BiquadEqualizer>();
  }
  equalizer->configure(sinkSampleRate, sinkChannelCount, sinkSampleFormat, equalizerGainsDb);
  MINILOG_INFO("audio equalizer configured: rate={} channels={} format={} active={}",
    sinkSampleRate, sinkChannelCount, static_cast<int>(sinkSampleFormat),
    equalizer->isActive() ? 1 : 0);
}

AudioRendererStats DecodeAudioRenderer::getRenderStats() const {
  AudioRendererStats stats;
  stats.decoderInitCount = decoderCounters.decoderInitCount.load(std::memory_order_relaxed);
  stats.decoderReleaseCount = decoderCounters.decoderReleaseCount.load(std::memory_order_relaxed);
  stats.inputBufferCount = decoderCounters.inputBufferCount.load(std::memory_order_relaxed);
  stats.renderedOutputBufferCount = decoderCounters.renderedOutputBufferCount.load(std::memory_order_relaxed);
  stats.skippedOutputBufferCount = decoderCounters.skippedOutputBufferCount.load(std::memory_order_relaxed);
  stats.droppedBufferCount = decoderCounters.droppedBufferCount.load(std::memory_order_relaxed);
  stats.sinkBackpressureCount = sinkBackpressureCount;
  if (audioSink != nullptr) {
    stats.xRunCountSupported = audioSink->isXRunCountSupported();
    if (stats.xRunCountSupported) {
      stats.xRunCount = audioSink->getXRunCount();
    }
  }
  return stats;
}

void DecodeAudioRenderer::handleMessage(int type, const Message* msg) {
  if (msg == nullptr) {
    return;
  }
  if (type == MSG_SET_VOLUME) {
    setVolume(UseMessageData<Volume>(msg->msgData).value());
  }
}

void DecodeAudioRenderer::onEnabled(bool joining, bool mayRenderStartOfStream) {
  MINILOG_DEBUG("onEnabled");
  decoderCounters = DecoderCounters();
}

void DecodeAudioRenderer::onPositionReset(int64_t positionUs, bool joining) {
  MINILOG_DEBUG("onPositionReset");
  audioSink->flush();
  currentPositionUs = positionUs;
  // Everything the decoder outputs until it reaches the new position is decode-only output (see
  // drainOutputBuffer).
  discardUntilUs = positionUs;
  const int64_t configuredAudioDelay = audioDelayUs.load(std::memory_order_acquire);
  audioDelayPending.store(configuredAudioDelay > 0, std::memory_order_release);
  audioDelayStartMs.store(0, std::memory_order_release);
  audioSkipRemainingUs.store(configuredAudioDelay < 0 ? -configuredAudioDelay : 0,
          std::memory_order_release);
  allowFirstBufferPositionDiscontinuity = true;
  allowPositionDiscontinuity = true;
  inputStreamEnded = false;
  outputStreamEnded = false;
  if (decoder != nullptr) {
    flushDecoder();
  }
}

void DecodeAudioRenderer::onStarted() {
  audioSink->play();
  MINILOG_DEBUG("onStarted");
}

void DecodeAudioRenderer::onStopped() {
  updateCurrentPosition();
  audioSink->pause();
  MINILOG_DEBUG("onStopped");
}

void DecodeAudioRenderer::onDisabled() {
  inputFormat.reset();
  audioTrackNeedsConfigure = true;
  releaseDecoder();
  audioSink->release();
  MINILOG_DEBUG("onDisabled");
}

void DecodeAudioRenderer::onReset() {
  audioSink->release();
  // A renderer that ended a boundary stream is reused for the next period: without clearing the
  // stream state its render() would keep calling playToEndOfStream() and the new period would never
  // produce audio, which froze the media clock after a gapless transition.
  inputStreamEnded = false;
  outputStreamEnded = false;
  inputBuffer = nullptr;
  outputBuffer = nullptr;
  outputBufferOffset = 0;
  lastRenderPositionUs = Definitions::kTimeUnset;
  if (loudnessNormalizer != nullptr) {
    loudnessNormalizer->reset();
  }
  MINILOG_DEBUG("onReset");
}

bool DecodeAudioRenderer::drainOutputBuffer() {
  // request next output buffer
  if (outputBuffer == nullptr) {
    outputBuffer = decoder->dequeueOutputBuffer();
    if (outputBuffer == nullptr) {
      return false;
    }
    outputBufferOffset = 0;
    if (outputBuffer->skippedOutputBufferCount > 0) {
      decoderCounters.skippedOutputBufferCount += outputBuffer->skippedOutputBufferCount;
      audioSink->handleDiscontinuity();
    }
    //    if (outputBuffer->isFirstSample()) {
    //      processFirstSampleOfStream();
    //    }
  }

  // handle end of stream
  if (outputBuffer->isEndOfStream()) {
    outputBuffer->release();
    outputBufferOffset = 0;
    if (decoderReinitializationState == kReinitializationStateWaitEndOfStream) {
      // We're waiting to re-initialize the decoder, and have now processed all final buffers.
      releaseDecoder();
      maybeInitDecoder();
      // The audio track may need to be recreated once the new output format is known.
      audioTrackNeedsConfigure = true;
    } else {
      outputBuffer = nullptr;
      processEndOfStream();
    }
    return false;
  }

  // configure audio sink
  if (audioTrackNeedsConfigure) {
    auto outputFormat = decoder->getOutputFormat();
    auto outputRate = outputFormat->getSampleRate();
    auto outputChannels = outputFormat->getChannelCount();
    auto outputSampleFormat = outputFormat->getSampleFormat();
    resampler.reset();
    const auto inputRate = inputFormat != nullptr ? inputFormat->getSampleRate() : MediaFormat::NO_VALUE;
    if (inputFormat != nullptr && inputFormat->getMimeType() == MimeTypes::AUDIO_MPEG
        && inputRate > 0 && inputRate != outputRate) {
      // The Media Foundation MPEG audio decoder only offers 44.1 and 32 kHz output, even for a
      // 48 kHz stream. Convert its output back to the rate of the file so that the sink and the
      // media clock use the rate of the media.
      resampler = CreateBuiltinResampleFactory()->createResample(
        AudioConfiguration(static_cast<uint64_t>(outputRate), static_cast<uint32_t>(outputChannels),
          outputSampleFormat),
        AudioConfiguration(static_cast<uint64_t>(inputRate), static_cast<uint32_t>(outputChannels),
          outputSampleFormat));
      if (resampler != nullptr) {
        outputRate = inputRate;
      }
    }
    // The sink is opened in exclusive mode on the default device, which is stereo on most PCs. Fold
    // a multichannel decoder output down to stereo here; six channels would not open on that device.
    const uint32_t sinkChannels = outputChannels > 2 ? 2u : outputChannels;
    auto format =
      AudioFormat::InitWithCommonFormat(outputSampleFormat,
        outputRate,
        sinkChannels,
        true);
    audioSink->configure(format.value());
    audioSink->flush();
    // The equalizer works on the decoder output, so it is (re)built whenever that format is known.
    sinkSampleRate = static_cast<int>(outputRate);
    sinkChannelCount = sinkChannels;
    sinkSampleFormat = outputSampleFormat;
    reconfigureEqualizer();
    reconfigureLoudnessNormalization();
    audioTrackNeedsConfigure = false;
  }

  // The audio decoder of some platforms (the WMF one, for example) does not restore the timestamps
  // of the frames it outputs after it has been flushed, so the first buffer written after a position
  // reset reports 0us. The sink anchors its media time to the timestamp of that first buffer, which
  // would restart the position from 0 instead of the seek target, so the renderer position is used
  // when the buffer timestamp is not usable.
  const int64_t bufferTimeUs = outputBuffer->timeUs();
  auto baseTimeUs = bufferTimeUs;
  if (baseTimeUs == 0 && currentPositionUs > 0) {
    baseTimeUs = currentPositionUs;
  }

  // The MPEG resampler converts the whole decoder buffer, so it replaces the buffer before the
  // chunked write. The original is no longer needed once the conversion succeeded.
  if (resampler != nullptr && inputFormat != nullptr) {
    const auto outputConfig = outputBuffer->getConfiguration();
    auto converted = std::make_shared<AVSampleBuffer>(
      AudioConfiguration(static_cast<uint64_t>(inputFormat->getSampleRate()),
        static_cast<uint32_t>(outputConfig.channelCount), outputConfig.sampleFormat));
    if (resampler->resample(outputBuffer, converted)) {
      outputBuffer->release();
      outputBuffer = std::move(converted);
      outputBufferOffset = 0;
    }
  }

  // The sink was configured for stereo (see the configure block), so a 5.1/7.1 frame is folded
  // before it is chunked and written; each chunk then has two channels.
  if (sinkChannelCount == 2 && outputBuffer->getConfiguration().channelCount > 2) {
    if (auto mixed = downmixToStereo(outputBuffer); mixed != nullptr) {
      outputBuffer->release();
      outputBuffer = std::move(mixed);
      outputBufferOffset = 0;
    }
  }

  const auto outputConfig = outputBuffer->getConfiguration();
  const size_t bytesPerFrame =
    MediaUtils::getBytesPerFrame(outputConfig.sampleFormat, outputConfig.channelCount);
  const uint8_t* const data = outputBuffer->array();
  const size_t totalBytes = outputBuffer->size();
  if (data == nullptr || totalBytes == 0 || bytesPerFrame == 0) {
    outputBuffer->release();
    outputBuffer = nullptr;
    outputBufferOffset = 0;
    return true;
  }

  // A decoder is allowed to return more audio in one buffer than the sink can hold -- the Darwin
  // decoder decodes every queued packet into one buffer, which for a five-second AAC track is far
  // more than the sink's ring. Writing that buffer whole is rejected, and retrying it forever keeps
  // the renderer unready while the playback position never moves. Splitting the buffer keeps the
  // sink fed and makes the renderer independent of the decoder's output granularity.
  const size_t remainingBytes = totalBytes - outputBufferOffset;
  size_t chunkBytes = std::min<size_t>(remainingBytes, kMaxFramesPerSinkWrite * bytesPerFrame);
  chunkBytes -= chunkBytes % bytesPerFrame;
  if (chunkBytes == 0) {
    chunkBytes = std::min<size_t>(remainingBytes, bytesPerFrame);
  }

  int64_t chunkTimeUs = baseTimeUs;
  if (outputConfig.sampleRate > 0) {
    const auto offsetFrames = static_cast<int64_t>(outputBufferOffset / bytesPerFrame);
    chunkTimeUs += offsetFrames * Definitions::kMicrosPerSecond /
                   static_cast<int64_t>(outputConfig.sampleRate);
  }

  // The output before the position this renderer was last reset to comes from the samples the
  // sample queue flagged with kDiscard: they were decoded only so that the decoder could reach the
  // media at the seek target, and they belong to the timeline the seek left behind. They must not
  // reach the sink, because writing them moves the media clock that the video renderer is driven by
  // away from the target again. The decoders do not report that themselves on every platform (the
  // WMF one outputs these frames with their original timestamp and no flag), so the reset position
  // is the watermark. The video renderer skips the frames it flagged the same way. The check is per
  // chunk: a buffer that starts before the watermark can still contain audio that follows it.
  if (discardUntilUs != Definitions::kTimeUnset && chunkTimeUs < discardUntilUs) {
    outputBufferOffset += chunkBytes;
    decoderCounters.skippedOutputBufferCount++;
    if (outputBufferOffset >= totalBytes) {
      outputBuffer->release();
      outputBuffer = nullptr;
      outputBufferOffset = 0;
    }
    return true;
  }

  // A positive audio delay must hold the samples, not merely shift their timestamps: the sink plays
  // whatever it receives immediately, so a timestamp-only shift changes the media clock but not what
  // the listener hears. The first output after a reset is held until the requested wall-clock delay
  // has elapsed; the sink then opens and audio starts later than video.
  const int64_t audioDelay = audioDelayUs.load(std::memory_order_acquire);
  if (audioDelay > 0 && audioDelayPending.load(std::memory_order_acquire)) {
    int64_t startMs = audioDelayStartMs.load(std::memory_order_acquire);
    const int64_t nowMs = SystemClock::CurrentTimeMillis();
    if (startMs == 0) {
      startMs = nowMs;
      audioDelayStartMs.store(startMs, std::memory_order_release);
    }
    if (nowMs < startMs + audioDelay / 1000) {
      // Keep the output buffer; the next render call retries this same chunk.
      return false;
    }
    audioDelayPending.store(false, std::memory_order_release);
  }

  // A negative delay advances audio: drop the first |D| of decoded samples and subtract D from the
  // timestamps that follow, so content from media D reaches the sink at media 0 while video still
  // starts at 0.
  int64_t skipRemaining = audioSkipRemainingUs.load(std::memory_order_acquire);
  if (audioDelay < 0 && skipRemaining > 0 && outputConfig.sampleRate > 0) {
    const auto chunkFrames = static_cast<int64_t>(chunkBytes / bytesPerFrame);
    const int64_t chunkDurationUs = chunkFrames * Definitions::kMicrosPerSecond /
                                    static_cast<int64_t>(outputConfig.sampleRate);
    if (chunkDurationUs <= skipRemaining) {
      outputBufferOffset += chunkBytes;
      skipRemaining -= chunkDurationUs;
      audioSkipRemainingUs.store(skipRemaining, std::memory_order_release);
      decoderCounters.skippedOutputBufferCount++;
      if (outputBufferOffset >= totalBytes) {
        outputBuffer->release();
        outputBuffer = nullptr;
        outputBufferOffset = 0;
      }
      return true;
    }
    const auto framesToSkip = static_cast<size_t>(
            (skipRemaining * static_cast<int64_t>(outputConfig.sampleRate) +
                    Definitions::kMicrosPerSecond - 1) /
            Definitions::kMicrosPerSecond);
    size_t skipBytes = std::min(chunkBytes, framesToSkip * bytesPerFrame);
    skipBytes -= skipBytes % bytesPerFrame;
    outputBufferOffset += skipBytes;
    chunkBytes -= skipBytes;
    chunkTimeUs += static_cast<int64_t>(skipBytes / bytesPerFrame) *
                   Definitions::kMicrosPerSecond / static_cast<int64_t>(outputConfig.sampleRate);
    audioSkipRemainingUs.store(0, std::memory_order_release);
  }

  int64_t sinkTimeUs = chunkTimeUs;
  if (audioDelay < 0) {
    sinkTimeUs = std::max<int64_t>(0, chunkTimeUs + audioDelay);
  }
  const uint8_t* chunk = data + outputBufferOffset;
  if (equalizer != nullptr && equalizer->isActive()) {
    // The filtered samples go to the sink from a scratch buffer. Processing only when the sink has
    // room keeps the filter state from advancing over a chunk that is then retried unprocessed.
    if (!audioSink->hasCapacityForNextBuffer()) {
      ++sinkBackpressureCount;
      return false;
    }
    equalizerScratch.resize(chunkBytes);
    std::memcpy(equalizerScratch.data(), chunk, chunkBytes);
    equalizer->process(equalizerScratch.data(), chunkBytes);
    chunk = equalizerScratch.data();
  }
  if (loudnessNormalizationEnabled && loudnessNormalizer != nullptr &&
      loudnessNormalizer->isConfigured() &&
      (outputConfig.sampleFormat == AudioSampleFormat::kInt16 ||
       outputConfig.sampleFormat == AudioSampleFormat::kFloat)) {
    if (!audioSink->hasCapacityForNextBuffer()) {
      ++sinkBackpressureCount;
      return false;
    }
    if (chunk != equalizerScratch.data()) {
      equalizerScratch.resize(chunkBytes);
      std::memcpy(equalizerScratch.data(), chunk, chunkBytes);
    }
    chunk = equalizerScratch.data();
    const size_t frames = chunkBytes / bytesPerFrame;
    if (outputConfig.sampleFormat == AudioSampleFormat::kInt16) {
      loudnessNormalizer->process(reinterpret_cast<int16_t*>(equalizerScratch.data()), frames);
    } else {
      loudnessNormalizer->process(reinterpret_cast<float*>(equalizerScratch.data()), frames);
    }
    const int64_t nowMs = SystemClock::CurrentTimeMillis();
    if (nowMs - lastLoudnessLogMs >= 2000 &&
        loudnessNormalizer->measuredSegments() >= 20) {
      lastLoudnessLogMs = nowMs;
      MINILOG_INFO("loudness: integrated={:.1f} LUFS gain={:+.1f} dB target={:.1f} segments={}",
        static_cast<double>(loudnessNormalizer->integratedLufs()),
        static_cast<double>(loudnessNormalizer->appliedGainDb()),
        static_cast<double>(loudnessNormalizer->targetLufs()),
        static_cast<unsigned long long>(loudnessNormalizer->measuredSegments()));
    }
  }
  const float balance = mBalance.load(std::memory_order_relaxed);
  if (balance != 0.0f && outputConfig.channelCount == 2) {
    // A balance of -1 keeps the left channel and silences the right one, and the other way around;
    // hard panning is the useful end point of the slider, so each side uses a linear taper.
    const float leftGain = balance <= 0.0f ? 1.0f : 1.0f - balance;
    const float rightGain = balance >= 0.0f ? 1.0f : 1.0f + balance;
    if (chunk != equalizerScratch.data()) {
      if (!audioSink->hasCapacityForNextBuffer()) {
        ++sinkBackpressureCount;
        return false;
      }
      equalizerScratch.assign(chunk, chunk + chunkBytes);
      chunk = equalizerScratch.data();
    }
    const size_t bytesPerSample = MediaUtils::getBytesPerFrame(outputConfig.sampleFormat, 1);
    const size_t frameBytes = bytesPerSample * 2;
    uint8_t* samples = equalizerScratch.data();
    for (size_t offset = 0; offset + frameBytes <= chunkBytes; offset += frameBytes) {
      for (int channel = 0; channel < 2; ++channel) {
        const float gain = channel == 0 ? leftGain : rightGain;
        uint8_t* sample = samples + offset + static_cast<size_t>(channel) * bytesPerSample;
        if (outputConfig.sampleFormat == AudioSampleFormat::kFloat) {
          *reinterpret_cast<float*>(sample) *= gain;
        } else if (outputConfig.sampleFormat == AudioSampleFormat::kInt16) {
          const float value = static_cast<float>(*reinterpret_cast<int16_t*>(sample)) * gain;
          *reinterpret_cast<int16_t*>(sample) = static_cast<int16_t>(std::clamp(value, -32768.0f, 32767.0f));
        } else if (outputConfig.sampleFormat == AudioSampleFormat::kInt32) {
          const double value = static_cast<double>(*reinterpret_cast<int32_t*>(sample)) * gain;
          *reinterpret_cast<int32_t*>(sample) = static_cast<int32_t>(std::clamp<double>(
            value, -2147483648.0, 2147483647.0));
        }
      }
    }
  }
  if (!audioSink->handleBuffer(chunk, chunkBytes, sinkTimeUs)) {
    // The sink has no room (or is not configured yet); the same chunk is retried on the next call.
    ++sinkBackpressureCount;
    return false;
  }

  outputBufferOffset += chunkBytes;
  if (outputBufferOffset < totalBytes) {
    return true;
  }

  decoderCounters.renderedOutputBufferCount++;
  outputBuffer->release();
  outputBuffer = nullptr;
  outputBufferOffset = 0;
  return true;
}

bool DecodeAudioRenderer::feedInputBuffer() {
  if (decoder == nullptr
      || decoderReinitializationState == kReinitializationStateWaitEndOfStream
      || inputStreamEnded) {
    // We need to reinitialize the decoder or the input stream has ended.
    return false;
  }

  // receives next input buffer
  if (inputBuffer == nullptr) {
    inputBuffer = decoder->dequeueInputBuffer();
    if (inputBuffer == nullptr) {
      return false;
    }
  }

  if (decoderReinitializationState == kReinitializationStateSignalEndOfStream) {
    inputBuffer->setFlags(AVBufferFlags::kEndOfStream);
    decoder->queueInputBuffer(inputBuffer);
    inputBuffer = nullptr;
    decoderReinitializationState = kReinitializationStateWaitEndOfStream;
    return false;
  }

  auto formatHolder = getFormatHolder();
  switch (readSource(formatHolder, inputBuffer.get(), false)) {
    case ReadDataResult::kResultNothingRead: {
      return false;
    }
    case ReadDataResult::kResultFormatRead: {
      onInputFormatChanged(formatHolder);
      return true;
    }
    case ReadDataResult::kResultBufferRead: {
      if (inputBuffer->isEndOfStream()) {
        inputStreamEnded = true;
        //        lastBufferInStreamPresentationTimeUs = largestQueuedPresentationTimeUs;
        decoder->queueInputBuffer(inputBuffer);
        inputBuffer = nullptr;
        return false;
      }

      //      if (!firstStreamSampleRead) {
      //        firstStreamSampleRead = true;
      //        inputBuffer->addFlag(BufferFlags::BUFFER_FLAG_FIRST_SAMPLE);
      //      }
      //      largestQueuedPresentationTimeUs = inputBuffer->timeUs();
      //      if (hasReadStreamToEnd() || inputBuffer->isLastSample()) {
      //        lastBufferInStreamPresentationTimeUs = largestQueuedPresentationTimeUs;
      //      }
      //      inputBuffer->flip();
      onQueueInputBuffer(inputBuffer);
      const auto cryptoInfo = inputBuffer->cryptoInfo();
      if (cryptoInfo != nullptr) {
        decoder->queueSecureInputBuffer(inputBuffer, cryptoInfo);
      } else {
        decoder->queueInputBuffer(inputBuffer);
      }
      inputBuffer = nullptr;
      decoderReceivedBuffers = true;
      decoderCounters.inputBufferCount++;
      return true;
    }
    default: {
      MINILOG_ERROR("Unknown read source result");
      break;
    }
  }

  return false;
}

void DecodeAudioRenderer::processEndOfStream() {
  outputStreamEnded = true;
  audioSink->playToEndOfStream();
}

void DecodeAudioRenderer::maybeInitDecoder() {
  if (decoder != nullptr || !inputFormat || decoderInitializationFailed) {
    return;
  }

#ifndef NDEBUG
  int64_t codecInitializingTimestamp = SystemClock::CurrentTimeMillis();
#endif

  TraceUtil::beginSection("createAudioDecoder");
  createDecoder(inputFormat);
  TraceUtil::endSection();

#ifndef NDEBUG
  int64_t codecInitializedTimestamp = SystemClock::CurrentTimeMillis();
  // log the initialization time
  MINILOG_DEBUG("initializationDurationMs: {}", (codecInitializedTimestamp - codecInitializingTimestamp));
#endif
  decoderCounters.decoderInitCount++;
  if (decoder == nullptr) {
    // No factory produced a decoder for this format (for example an audio codec the FFmpeg build
    // does not carry). Retrying on every render pass burned the whole playback thread; skip the
    // track once instead so a video-only file still plays and a mixed file keeps its video.
    decoderInitializationFailed = true;
    MINILOG_ERROR("no audio decoder for {}; skipping the track", inputFormat->getMimeType());
    if (audioSink != nullptr) {
      processEndOfStream();
    } else {
      inputStreamEnded = true;
    }
  }
}

void DecodeAudioRenderer::createDecoder(const std::shared_ptr<MediaFormat>& format) {
  TraceUtil::beginSection("createAudioDecoder");
  if (format->getMaxInputSize() == MediaFormat::NO_VALUE) {
    format->setMaxInputSize(DEFAULT_INPUT_BUFFER_SIZE);
  }
  const AudioFormatType codecType = MediaUtils::convertToAudioFormatType(format->getMimeType());
  // A factory may claim a codec and still fail to negotiate an output format (the Windows Media
  // Foundation AC-3 decoder does exactly that for 5.1 audio). Treating configure() failure as
  // "unsupported" is what lets the FFmpeg decoder take over instead of interrupting playback.
  const auto tryFactory = [this, &format, codecType](AudioCodecFactory& factory)
          -> std::unique_ptr<AudioDecoder> {
    if (!factory.isSupportedCodec(codecType, true)) {
      return nullptr;
    }
    auto candidate = factory.createDecoder(format->getMimeType(), false);
    if (candidate == nullptr) {
      return nullptr;
    }
    candidate->setOutputStartTimeUs(getLastResetPositionUs());
    if (!candidate->configure(format)) {
      MINILOG_WARN("the {} audio decoder could not be configured; trying the next one", format->getMimeType());
      candidate->release();
      return nullptr;
    }
    candidate->start();
    return candidate;
  };
  {
    const auto builtinFactory = CreateBuiltinAudioCodecFactory();
    decoder = tryFactory(*builtinFactory);
  }
#if defined(CORAL_SUPPORTS_FFMPEG)
  // Linux has no platform audio decoder; the FFmpeg software decoder is the playback decoder there.
  if (decoder == nullptr) {
    FfmpegAudioCodecFactory ffmpegFactory;
    decoder = tryFactory(ffmpegFactory);
  }
#endif
  TraceUtil::endSection();
}

void DecodeAudioRenderer::releaseDecoder() {
  inputBuffer.reset();
  outputBuffer.reset();
  outputBufferOffset = 0;
  resampler.reset();
  decoderReinitializationState = kReinitializationStateNone;
  decoderReceivedBuffers = false;
  if (decoder != nullptr) {
    decoderCounters.decoderReleaseCount++;
    decoder->stop();
    decoder->release();
    decoder = nullptr;
  }
}

void DecodeAudioRenderer::flushDecoder() {
  if (decoderReinitializationState != kReinitializationStateNone) {
    releaseDecoder();
    maybeInitDecoder();
  } else {
    inputBuffer.reset();
    if (outputBuffer) {
      outputBuffer->release();
    }
    outputBuffer.reset();
    outputBufferOffset = 0;
    decoder->flush();
    decoderReceivedBuffers = false;
  }
}

void DecodeAudioRenderer::onInputFormatChanged(FormatHolder& formatHolder) {
  if (formatHolder.format == nullptr) {
    // A format read that carries no format cannot be acted on: the decoder and the gapless metadata
    // below both need it. This happens when a source reports a format for a sample that was queued
    // before the source knew one; ignoring it keeps the current format, which is what it means.
    MINILOG_WARN("A format read carried no format; it is ignored");
    return;
  }
  auto oldFormat = std::move(inputFormat);
  inputFormat = formatHolder.format;
  decoderInitializationFailed = false;
  MINILOG_INFO("input format:{}", inputFormat->toString());
  // HLS re-reports the same track format for every segment. Releasing and recreating the decoder
  // for an unchanged sample rate/channel count/csd wastes a decoder per segment (and can starve the
  // stop message); only a real configuration change needs a new decoder.
  const bool sameConfiguration =
    decoder != nullptr && oldFormat != nullptr &&
    oldFormat->getMimeType() == inputFormat->getMimeType() &&
    oldFormat->getSampleRate() == inputFormat->getSampleRate() &&
    oldFormat->getChannelCount() == inputFormat->getChannelCount() &&
    oldFormat->csdList() == inputFormat->csdList();
  if (sameConfiguration) {
    // A repeated report of the same track (HLS does this per segment): keep the decoder and the
    // configured output stream, only refresh the gapless metadata.
    encoderDelay = inputFormat->getEncoderDelay();
    encoderPadding = inputFormat->getEncoderPadding();
    return;
  }
  if (decoder == nullptr) {
    maybeInitDecoder();
  } else {
    if (decoderReceivedBuffers) {
      // Signal end of stream and wait for any final output buffers before re-initialization.
      decoderReinitializationState = kReinitializationStateSignalEndOfStream;
    } else {
      // There aren't any final output buffers, so release the decoder immediately.
      releaseDecoder();
      maybeInitDecoder();
      audioTrackNeedsConfigure = true;
    }
  }

  encoderDelay = inputFormat->getEncoderDelay();
  encoderPadding = inputFormat->getEncoderPadding();
}

void DecodeAudioRenderer::onQueueInputBuffer(const std::shared_ptr<AVPacketBuffer>& buffer) {
  if (allowFirstBufferPositionDiscontinuity && !buffer->isDiscard()) {
    auto timeUs = buffer->timeUs();
    if (std::abs(timeUs - currentPositionUs) > 500000) {
      currentPositionUs = timeUs;
    }
    allowFirstBufferPositionDiscontinuity = false;
  }
}

void DecodeAudioRenderer::updateCurrentPosition() {
  const auto newCurrentPositionUs = audioSink->getCurrentPositionUs(isEnded());
  if (newCurrentPositionUs != AudioOutputSink::CURRENT_POSITION_NOT_SET) {
    currentPositionUs =
      allowPositionDiscontinuity
        ? newCurrentPositionUs
        : std::max(currentPositionUs, newCurrentPositionUs);
    allowPositionDiscontinuity = false;
  }
}

bool DecodeAudioRenderer::shouldContinueRendering(const int64_t renderStartTimeMs) const {
  // Same as ExoPlayer: the loop is bounded by the configured render time limit, not by the instant
  // rendering started. Comparing the elapsed time against the start timestamp made the condition
  // true forever, so a configured limit was ignored.
  return renderTimeLimitMs == Definitions::kTimeUnset ||
         SystemClock::CurrentTimeMillis() - renderStartTimeMs < renderTimeLimitMs;
}

//--------------------------------------------------------------------------------------------------

void DecodeAudioRenderer::OutputSinkListener::onPositionDiscontinuity() {
  // We are out of sync so allow currentPositionUs to jump backwards.
  renderer.allowPositionDiscontinuity = true;
  MINILOG_DEBUG("onPositionDiscontinuity");
}

void DecodeAudioRenderer::OutputSinkListener::onOffloadBufferEmptying() {
  MINILOG_DEBUG("onOffloadBufferEmptying");
  if (renderer.wakeupListener != nullptr) {
    renderer.wakeupListener->onWakeup();
  }
}

void DecodeAudioRenderer::OutputSinkListener::onOffloadBufferFull(const int64_t bufferEmptyingDeadlineMs) {
  MINILOG_DEBUG("onOffloadBufferFull: {}", bufferEmptyingDeadlineMs);
  if (renderer.wakeupListener != nullptr) {
    renderer.wakeupListener->onSleep(bufferEmptyingDeadlineMs);
  }
}

} // namespace coral
