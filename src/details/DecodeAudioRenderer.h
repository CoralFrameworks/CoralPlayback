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

#ifndef CORAL_PLAYBACK_DETAILS_DECODE_AUDIO_RENDERER_H
#define CORAL_PLAYBACK_DETAILS_DECODE_AUDIO_RENDERER_H

#include "BaseRenderer.h"
#include <coral/audio/Resample.h>

#include "DecoderCounters.h"
#include "BiquadEqualizer.h"

#include <coral/playback/AudioRenderStats.h>

#include <coral/audio/AudioOutputSink.h>
#include <coral/source/FormatHolder.h>

#include <coral/codec/MediaCodec.h>
#include <coral/media/PacketBuffer.h>

#include <atomic>
#include <memory>
#include <string>
#include <vector>

namespace coral {

class LoudnessNormalizer;

/**
 * The implementation of the Renderer for decoding and rendering audio
 */
class DecodeAudioRenderer final : public BaseRenderer, public MediaClock {
public:
  DecodeAudioRenderer();

  explicit DecodeAudioRenderer(const std::string& deviceId);

  explicit DecodeAudioRenderer(const std::shared_ptr<AudioOutputSink>& audioOutput) noexcept;

  /** Positive values delay audio, negative values advance it. Thread-safe. */
  void setAudioDelayUs(int64_t delayUs) noexcept {
    audioDelayUs.store(delayUs, std::memory_order_release);
    audioDelayPending.store(delayUs > 0, std::memory_order_release);
    audioDelayStartMs.store(0, std::memory_order_release);
    audioSkipRemainingUs.store(delayUs < 0 ? -delayUs : 0, std::memory_order_release);
  }

  ~DecodeAudioRenderer() override;

  void setWakeupListener(const std::shared_ptr<WakeupListener>& wakeupListener) override;

  void render(int64_t positionUs, int64_t elapsedRealtimeUs) override;

  void handleMessage(int type, const Message* msg) override;

  bool isReady() override;

  bool isEnded() override;

  MediaClock* getMediaClock() override;

  [[nodiscard]] bool hasUsableClock() const override;

  int64_t getPositionUs() override;

  void setPlaybackParameters(const Parameters& playbackParameters) override;

  const Parameters& getPlaybackParameters() const override {
    return mParameters;
  }

  void setVolume(float volume);

  /**
   * Sets the ten-band equalizer gains in dB (empty or flat bypasses it).
   *
   * <p>Must be called on the playback thread: music and video files play through the same renderer,
   * and the audio sink expects its PCM stream to be produced by one thread only.
   */
  void setEqualizerBandGains(std::vector<float> gainsDb);

  /** Sets the stereo balance (-1 left only … +1 right only), applied before the sink. */
  void setBalance(float balance);

  /**
   * Enables EBU R128 loudness normalisation (target -16 LUFS) on the PCM written to the sink.
   *
   * <p>The measurement runs on the decoded, equalised stream and the gain is applied before the
   * sink, so the media clock and the volume control are unaffected. Must be called on the playback
   * thread, like the equalizer.
   */
  void setLoudnessNormalizationEnabled(bool enabled);
  [[nodiscard]] bool isLoudnessNormalizationEnabled() const noexcept {
    return loudnessNormalizationEnabled;
  }

  /** Returns a snapshot of this renderer's decoder and sink counters. */
  [[nodiscard]] AudioRendererStats getRenderStats() const;

  const char* getName() const override {
    return "DecodeAudioRenderer";
  }

  Capabilities supportsFormat(const std::shared_ptr<MediaFormat>& format) override;

  AdaptiveSupport supportsMixedMimeTypeAdaptation() override {
    return ADAPTIVE_NOT_SEAMLESS;
  }

protected:
  static FormatSupport
  supportsFormatInternal(const std::shared_ptr<MediaFormat>& format);

  bool sinkSupportsFormat(const std::shared_ptr<MediaFormat>& format);

  int getSinkFormatSupport(const std::shared_ptr<MediaFormat>& format);

  void onPositionReset(int64_t positionUs, bool joining) override;

  void onStarted() override;

  void onStopped() override;

  void onDisabled() override;

  void onReset() override;

  void onEnabled(bool joining, bool mayRenderStartOfStream) override;

private:
  bool drainOutputBuffer();

  /**
   * Rebuilds the equalizer for the decoder output format the sink was configured with.
   *
   * Called when the format is configured and whenever the gains change; a renderer that has not been
   * configured yet keeps the gains and builds the filter later.
   */
  void reconfigureEqualizer();

  /** Creates or reconfigures the loudness normaliser for the sink format. */
  void reconfigureLoudnessNormalization();

  bool feedInputBuffer();

  void processEndOfStream();

  void maybeInitDecoder();

  void createDecoder(const std::shared_ptr<MediaFormat>& format);

  void releaseDecoder();

  void flushDecoder();

  void onInputFormatChanged(FormatHolder& formatHolder);

  void onQueueInputBuffer(const std::shared_ptr<AVPacketBuffer>& buffer);

  void updateCurrentPosition();

  bool shouldContinueRendering(int64_t renderStartTimeMs) const;

  /**
   * The decoder does not need to be re-initialized.
   */
  static constexpr int kReinitializationStateNone = 0;

  /**
   * The input format has changed in a way that requires the decoder to be
   * re-initialized, but we haven't yet signaled an end of stream to the
   * existing decoder. We need to do so in order to ensure that it outputs any
   * remaining buffers before we release it.
   */
  static constexpr int kReinitializationStateSignalEndOfStream = 1;

  /**
   * The input format has changed in a way that requires the decoder to be
   * re-initialized, and we've signaled an end of stream to the existing
   * decoder. We're waiting for the decoder to output an end of stream signal to
   * indicate that it has output any remaining buffers before we release it.
   */
  static constexpr int kReinitializationStateWaitEndOfStream = 2;

  /** The default input buffer size. */
  static constexpr int DEFAULT_INPUT_BUFFER_SIZE = 960 * 6;

  int64_t renderTimeLimitMs;
  Parameters mParameters;
  std::shared_ptr<AudioOutputSink> audioSink;
  std::shared_ptr<WakeupListener> wakeupListener;

  DecoderCounters decoderCounters{};
  uint64_t sinkBackpressureCount = 0;
  std::shared_ptr<MediaFormat> inputFormat;
  int encoderDelay;
  int encoderPadding;
  std::unique_ptr<AudioDecoder> decoder;

  /**
   * Converts the output of a decoder which does not offer the sample rate of the media, e.g. the
   * Windows MP3 decoder, back to the rate of the original file.
   */
  std::unique_ptr<Resample> resampler;

  /** The equalizer that runs before the sink, and the gains it was configured with. */
  std::unique_ptr<BiquadEqualizer> equalizer;

  /** EBU R128 normaliser that runs after the equalizer and before the balance. */
  std::unique_ptr<LoudnessNormalizer> loudnessNormalizer;
  bool loudnessNormalizationEnabled = false;
  int64_t lastLoudnessLogMs = 0;
  std::vector<float> equalizerGainsDb;
  /** Stereo balance: -1 left only, 0 centred, +1 right only. */
  std::atomic<float> mBalance{ 0.0f };
  /** Reused for the processed chunk; owned here so the audio thread does not allocate per write. */
  std::vector<uint8_t> equalizerScratch;
  /** The decoder output format the sink was configured with, for {@link #reconfigureEqualizer}. */
  int sinkSampleRate = 0;
  int sinkChannelCount = 0;
  AudioSampleFormat sinkSampleFormat = AudioSampleFormat::kInvalid;

  std::shared_ptr<AVPacketBuffer> flagsOnlyBuffer;
  std::shared_ptr<AVPacketBuffer> inputBuffer;
  std::shared_ptr<AVSampleBuffer> outputBuffer;
  /** Bytes of outputBuffer already written to the sink. */
  size_t outputBufferOffset = 0;
  /** The largest number of frames written to the sink in one call. */
  static constexpr size_t kMaxFramesPerSinkWrite = 1024;

  int decoderReinitializationState;
  bool decoderReceivedBuffers;
  /** True after no factory could create a decoder for the current input format. */
  bool decoderInitializationFailed = false;
  bool audioTrackNeedsConfigure;

  int64_t currentPositionUs;
  std::atomic<int64_t> audioDelayUs{ 0 };
  std::atomic_bool audioDelayPending{ false };
  std::atomic<int64_t> audioDelayStartMs{ 0 };
  /** For a negative delay: samples still to drop before the sink starts. */
  std::atomic<int64_t> audioSkipRemainingUs{ 0 };
  /**
   * The position the renderer was last reset to, which is also the seek target: output with an
   * earlier timestamp comes from the samples the sample queue decoded only to reach that target and
   * must not be written to the sink. {@link Definitions::kTimeUnset} when there is no such output.
   */
  int64_t discardUntilUs;
  bool allowFirstBufferPositionDiscontinuity;
  bool allowPositionDiscontinuity;
  bool inputStreamEnded;
  bool outputStreamEnded;
  /** Position and time of the last render invocation, used to detect a stalled boundary clock. */
  int64_t lastRenderPositionUs = Definitions::kTimeUnset;
  int64_t lastRenderAdvanceMs = 0;

  class OutputSinkListener final : public AudioOutputSink::Listener {
  private:
    DecodeAudioRenderer& renderer;

  public:
    explicit OutputSinkListener(DecodeAudioRenderer& renderer) noexcept
      : renderer(renderer) {
    }

    void onPositionDiscontinuity() override;

    void onOffloadBufferEmptying() override;

    void onOffloadBufferFull(int64_t bufferEmptyingDeadlineMs) override;
  };
};

} // namespace coral

#endif // CORAL_PLAYBACK_DETAILS_DECODE_AUDIO_RENDERER_H
