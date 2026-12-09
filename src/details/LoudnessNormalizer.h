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

#ifndef CORAL_PLAYBACK_LOUDNESS_NORMALIZER_H
#define CORAL_PLAYBACK_LOUDNESS_NORMALIZER_H

#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

#include <coral/media/Types.h>

namespace coral {

/**
 * Real-time loudness normalisation (EBU R128 / ITU-R BS.1770).
 *
 * Measures the integrated loudness of the PCM stream with K-weighting and 400 ms gating windows,
 * and applies a slowly adapting gain towards a target (default -16 LUFS) with a peak guard so the
 * output does not clip. It runs in the audio renderer before the sink, on interleaved PCM.
 *
 * The measurement follows BS.1770: a high-shelf pre-filter, an RLB high-pass, 400 ms blocks with a
 * 100 ms hop, an absolute gate at -70 LUFS and a relative gate 10 LU below the ungated loudness.
 * The class is not thread-safe: the renderer calls it from its audio thread only.
 */
class LoudnessNormalizer {
 public:
  LoudnessNormalizer();
  ~LoudnessNormalizer();

  /** Enables the gain stage; measurement still runs so enabling takes effect immediately. */
  void setEnabled(bool enabled);
  [[nodiscard]] bool isEnabled() const noexcept { return mEnabled; }

  /** Target integrated loudness in LUFS (default -16, the usual streaming target). */
  void setTargetLufs(float target) noexcept;
  [[nodiscard]] float targetLufs() const noexcept { return mTargetLufs; }

  /** Maximum gain applied to quiet material, in dB (default 12). */
  void setMaxGainDb(float gainDb) noexcept;

  /**
   * Configures the filters for an interleaved PCM format.
   *
   * Only int16 and float are processed; other formats leave the class inactive, because a lossy
   * conversion just to normalise would be worse than playing the samples as they are.
   */
  void configure(int sampleRate, int channelCount, AudioSampleFormat format);

  /** Forgets the measurement and gain history (a seek or a track change). */
  void reset();

  /** Processes @p frameCount interleaved 16-bit frames in place. */
  void process(int16_t* samples, size_t frameCount);

  /** Processes @p frameCount interleaved float frames in place. */
  void process(float* samples, size_t frameCount);

  /** The integrated loudness of the input measured so far, or 0 when the gate has no blocks. */
  [[nodiscard]] float integratedLufs() const noexcept { return mIntegratedLufs; }

  /** The gain currently applied, in dB. */
  [[nodiscard]] float appliedGainDb() const noexcept { return mAppliedGainDb; }

  /** Number of 100 ms measurement segments completed. */
  [[nodiscard]] uint64_t measuredSegments() const noexcept { return mSegmentCount; }

  /** Whether the configured format is supported and the filters are ready. */
  [[nodiscard]] bool isConfigured() const noexcept { return mConfigured; }

  /** One BS.1770 biquad with its two state variables (public so the filter design can live in the
   *  implementation file). */
  struct Biquad {
    float b0 = 1.0f;
    float b1 = 0.0f;
    float b2 = 0.0f;
    float a1 = 0.0f;
    float a2 = 0.0f;
    float z1 = 0.0f;
    float z2 = 0.0f;

    [[nodiscard]] float process(float x) noexcept {
      const float y = b0 * x + z1;
      z1 = b1 * x - a1 * y + z2;
      z2 = b2 * x - a2 * y;
      return y;
    }

    void resetState() noexcept {
      z1 = 0.0f;
      z2 = 0.0f;
    }
  };

 private:
  struct ChannelFilter {
    Biquad shelf;
    Biquad highPass;
  };

  void designFilters();
  void accumulate(float sample, int channel) noexcept;
  void finishSegment();
  [[nodiscard]] float integratedFromBlocks() const;
  void updateGain();

  bool mEnabled = false;
  bool mConfigured = false;
  bool mWarnedUnsupported = false;
  int mSampleRate = 0;
  int mChannelCount = 0;
  AudioSampleFormat mFormat = AudioSampleFormat::kInvalid;
  float mTargetLufs = -16.0f;
  float mMaxGainDb = 12.0f;

  std::vector<ChannelFilter> mFilters;
  /** Sum of K-weighted squares per channel for the 100 ms segment being accumulated. */
  std::vector<double> mSegmentEnergy;
  /** Energy of the last four 100 ms segments, i.e. the 400 ms gating window. */
  std::deque<double> mWindowSegments;
  /** Mean-square of each completed 400 ms block, for the integrated gating. */
  std::deque<double> mBlockEnergies;
  size_t mSegmentFrames = 0;
  size_t mSegmentFrameCount = 0;
  uint64_t mSegmentCount = 0;

  /** Raw peak of the last second, used to keep the gain from clipping. */
  std::deque<float> mSegmentPeaks;
  float mCurrentSegmentPeak = 0.0f;

  float mAppliedGainDb = 0.0f;
  float mIntegratedLufs = 0.0f;

  /** The most recent 100 ms segment energies are kept to compute the integrated loudness. */
  static constexpr size_t kMaxBlockEnergies = 36000;  // one hour at a 100 ms hop
};

} // namespace coral

#endif // CORAL_PLAYBACK_LOUDNESS_NORMALIZER_H
