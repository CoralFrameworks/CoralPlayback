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

#include "BiquadEqualizer.h"

#include <minilog/log.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <type_traits>

namespace coral {

namespace {

constexpr std::array<float, BiquadEqualizer::kBandCount> kFrequencies = {
  31.0f, 62.0f, 125.0f, 250.0f, 500.0f, 1000.0f, 2000.0f, 4000.0f, 8000.0f, 16000.0f
};

/** The quality factor of one band; 1.4 is about one octave wide per band. */
constexpr float kBandQ = 1.4f;

/** A gain below this is treated as flat, so the band costs nothing. */
constexpr float kFlatThresholdDb = 0.01f;

} // namespace anonymous

const float* BiquadEqualizer::bandFrequencies() noexcept {
  return kFrequencies.data();
}

void BiquadEqualizer::configure(const int sampleRate, const int channelCount,
    const AudioSampleFormat format, const std::vector<float>& gainsDb) {
  sampleRate_ = sampleRate;
  channelCount_ = std::clamp(channelCount, 0, 8);
  format_ = format;
  active_ = false;
  for (auto& band: bands_) {
    band = Biquad{};
  }
  if (sampleRate <= 0 || channelCount_ <= 0 ||
      (format != AudioSampleFormat::kInt16 && format != AudioSampleFormat::kInt32 &&
        format != AudioSampleFormat::kFloat)) {
    return;
  }
  if (gainsDb.size() != kBandCount) {
    return;
  }
  const bool flat = std::all_of(gainsDb.begin(), gainsDb.end(), [](const float gain) {
    return std::abs(gain) < kFlatThresholdDb;
  });
  if (flat) {
    return;
  }

  const double fs = static_cast<double>(sampleRate);
  for (int band = 0; band < kBandCount; ++band) {
    // A band whose centre is above Nyquist cannot be realized; leave it as the pass-through filter.
    const double frequency = std::min(static_cast<double>(kFrequencies[band]), fs * 0.49);
    if (frequency <= 0.0 || frequency >= fs * 0.5) {
      continue;
    }
    const double amplitude = std::pow(10.0, static_cast<double>(gainsDb[band]) / 40.0);
    const double omega = 2.0 * 3.14159265358979323846 * frequency / fs;
    const double alpha = std::sin(omega) / (2.0 * kBandQ);
    const double cosOmega = std::cos(omega);
    const double a0 = 1.0 + alpha / amplitude;
    bands_[band].b0 = static_cast<float>((1.0 + alpha * amplitude) / a0);
    bands_[band].b1 = static_cast<float>((-2.0 * cosOmega) / a0);
    bands_[band].b2 = static_cast<float>((1.0 - alpha * amplitude) / a0);
    bands_[band].a1 = static_cast<float>((-2.0 * cosOmega) / a0);
    bands_[band].a2 = static_cast<float>((1.0 - alpha / amplitude) / a0);
    bands_[band].reset();
  }
  active_ = true;
}

template <typename Sample>
void BiquadEqualizer::processSamples(uint8_t* data, const std::size_t bytes, const float scale) {
  const std::size_t frames = bytes / (sizeof(Sample) * static_cast<std::size_t>(channelCount_));
  auto* samples = reinterpret_cast<Sample*>(data);
  for (std::size_t frame = 0; frame < frames; ++frame) {
    for (int channel = 0; channel < channelCount_; ++channel) {
      const std::size_t index = frame * static_cast<std::size_t>(channelCount_) +
                                static_cast<std::size_t>(channel);
      float value = static_cast<float>(samples[index]) / scale;
      for (auto& band: bands_) {
        const float filtered = band.b0 * value + band.z1[static_cast<std::size_t>(channel)];
        band.z1[static_cast<std::size_t>(channel)] =
            band.b1 * value - band.a1 * filtered + band.z2[static_cast<std::size_t>(channel)];
        band.z2[static_cast<std::size_t>(channel)] = band.b2 * value - band.a2 * filtered;
        value = filtered;
      }
      if constexpr (std::is_floating_point_v<Sample>) {
        if (!std::isfinite(value)) {
          value = 0.0f;
        }
        samples[index] = std::clamp(value, -1.0f, 1.0f);
      } else {
        const float clipped = std::clamp(value, -1.0f, 1.0f);
        samples[index] = static_cast<Sample>(std::lround(clipped * scale));
      }
    }
  }
}

void BiquadEqualizer::process(uint8_t* data, const std::size_t bytes) {
  if (!active_ || data == nullptr || bytes == 0) {
    return;
  }
  switch (format_) {
    case AudioSampleFormat::kInt16:
      processSamples<int16_t>(data, bytes, 32768.0f);
      break;
    case AudioSampleFormat::kInt32:
      processSamples<int32_t>(data, bytes, 2147483648.0f);
      break;
    case AudioSampleFormat::kFloat:
      processSamples<float>(data, bytes, 1.0f);
      break;
    default:
      break;
  }
}

} // namespace coral
