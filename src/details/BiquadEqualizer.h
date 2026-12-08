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

#ifndef CORAL_PLAYBACK_DETAILS_BIQUAD_EQUALIZER_H
#define CORAL_PLAYBACK_DETAILS_BIQUAD_EQUALIZER_H

#include <coral/media/Types.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace coral {

/**
 * A ten-band peaking equalizer for interleaved PCM.
 *
 * <p>It runs on the audio render thread, between the decoder and the audio sink, so it is available on
 * every platform — the Apple `AudioUnitEqualizer` is only usable where AudioToolbox is. Each band is
 * an RBJ audio-EQ-cookbook peaking filter (Q = 1.4, which makes neighbouring bands overlap slightly
 * like the tone controls of a commercial player); the bands are cascaded per channel.
 *
 * <p>The format is the decoder output format, so the filter knows how to read and write `kInt16`,
 * `kInt32` and `kFloat`; another format bypasses it rather than corrupting the samples.
 */
class BiquadEqualizer final {
public:
  static constexpr int kBandCount = 10;

  /** The centre frequencies of the bands, in Hz; the same order as the gain array. */
  [[nodiscard]] static const float* bandFrequencies() noexcept;

  /**
   * Resets the filter state and rebuilds the coefficients.
   *
   * <p>An empty gain list, a gain list of the wrong size, or one that is flat (every gain within
   * 0.01 dB of zero) turns the equalizer off, which makes the renderer skip the copy entirely.
   */
  void configure(int sampleRate, int channelCount, AudioSampleFormat format,
      const std::vector<float>& gainsDb);

  /** Processes interleaved PCM in place; a no-op when {@link #isActive()} is false. */
  void process(uint8_t* data, std::size_t bytes);

  [[nodiscard]] bool isActive() const noexcept { return active_; }

  [[nodiscard]] int sampleRate() const noexcept { return sampleRate_; }

  [[nodiscard]] int channelCount() const noexcept { return channelCount_; }

private:
  struct Biquad {
    float b0 = 1.0f;
    float b1 = 0.0f;
    float b2 = 0.0f;
    float a1 = 0.0f;
    float a2 = 0.0f;
    std::array<float, 8> z1{};
    std::array<float, 8> z2{};

    void reset() {
      z1.fill(0.0f);
      z2.fill(0.0f);
    }
  };

  template <typename Sample>
  void processSamples(uint8_t* data, std::size_t bytes, float scale);

  std::array<Biquad, kBandCount> bands_{};
  int sampleRate_ = 0;
  int channelCount_ = 0;
  AudioSampleFormat format_ = AudioSampleFormat::kInvalid;
  bool active_ = false;
};

} // namespace coral

#endif // CORAL_PLAYBACK_DETAILS_BIQUAD_EQUALIZER_H
