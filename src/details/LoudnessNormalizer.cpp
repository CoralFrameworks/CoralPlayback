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

#include "LoudnessNormalizer.h"

#include <algorithm>
#include <cmath>

#include <minilog/log.h>

namespace coral {
namespace {

constexpr double kPi = 3.14159265358979323846;
/** BS.1770 absolute gate: blocks quieter than this never contribute. */
constexpr double kAbsoluteGateLufs = -70.0;
/** BS.1770 relative gate, in LU below the ungated loudness. */
constexpr double kRelativeGateLu = 10.0;
/** The channel weights of BS.1770 for a stereo sink (surrounds would be 1.41). */
constexpr double kChannelWeight = 1.0;
/** Gain smoothing time constant: 0.8 s avoids pumping on a single loud block. */
constexpr double kGainSmoothingSeconds = 0.6;
/** Leave this much of the int16 range for the peak guard (about -0.5 dBFS). */
constexpr double kPeakCeiling = 0.94;
/** Measurement needs this long before the gain is allowed to move. */
constexpr uint64_t kMinimumSegments = 12;

/** The K-weighting pre-filter (high shelf) from ITU-R BS.1770-4. */
void designShelf(LoudnessNormalizer::Biquad* filter, const double sampleRate) {
  constexpr double f0 = 1681.974450955533;
  constexpr double gainDb = 3.999843853973347;
  constexpr double q = 0.7071752369554196;
  const double k = std::tan(kPi * f0 / sampleRate);
  const double vh = std::pow(10.0, gainDb / 20.0);
  const double vb = std::pow(vh, 0.4996667741545416);
  const double a0 = 1.0 + k / q + k * k;
  filter->b0 = static_cast<float>((vh + vb * k / q + k * k) / a0);
  filter->b1 = static_cast<float>(2.0 * (k * k - vh) / a0);
  filter->b2 = static_cast<float>((vh - vb * k / q + k * k) / a0);
  filter->a1 = static_cast<float>(2.0 * (k * k - 1.0) / a0);
  filter->a2 = static_cast<float>((1.0 - k / q + k * k) / a0);
}

/** The RLB high-pass of ITU-R BS.1770-4. */
void designHighPass(LoudnessNormalizer::Biquad* filter, const double sampleRate) {
  constexpr double f0 = 38.13547087602444;
  constexpr double q = 0.5003270373238773;
  const double k = std::tan(kPi * f0 / sampleRate);
  const double a0 = 1.0 + k / q + k * k;
  filter->b0 = static_cast<float>(1.0 / a0);
  filter->b1 = static_cast<float>(-2.0 / a0);
  filter->b2 = static_cast<float>(1.0 / a0);
  filter->a1 = static_cast<float>(2.0 * (k * k - 1.0) / a0);
  filter->a2 = static_cast<float>((1.0 - k / q + k * k) / a0);
}

} // namespace anonymous

LoudnessNormalizer::LoudnessNormalizer() = default;
LoudnessNormalizer::~LoudnessNormalizer() = default;

void LoudnessNormalizer::setEnabled(const bool enabled) {
  mEnabled = enabled;
}

void LoudnessNormalizer::setTargetLufs(const float target) noexcept {
  if (std::isfinite(target) && target < 0.0f) {
    mTargetLufs = target;
  }
}

void LoudnessNormalizer::setMaxGainDb(const float gainDb) noexcept {
  if (std::isfinite(gainDb) && gainDb >= 0.0f) {
    mMaxGainDb = std::min(gainDb, 30.0f);
  }
}

void LoudnessNormalizer::configure(const int sampleRate, const int channelCount,
    const AudioSampleFormat format) {
  mConfigured = false;
  mSampleRate = sampleRate;
  mChannelCount = channelCount;
  mFormat = format;
  if (sampleRate <= 0 || channelCount <= 0) {
    return;
  }
  if (format != AudioSampleFormat::kInt16 && format != AudioSampleFormat::kFloat) {
    if (!mWarnedUnsupported) {
      MINILOG_WARN("loudness normalization does not process sample format {}; it is bypassed",
        static_cast<int>(format));
      mWarnedUnsupported = true;
    }
    return;
  }
  mFilters.assign(static_cast<size_t>(channelCount), ChannelFilter{});
  for (ChannelFilter& filter: mFilters) {
    designShelf(&filter.shelf, sampleRate);
    designHighPass(&filter.highPass, sampleRate);
    filter.shelf.resetState();
    filter.highPass.resetState();
  }
  mSegmentEnergy.assign(static_cast<size_t>(channelCount), 0.0);
  mSegmentFrames = static_cast<size_t>(std::max(1, sampleRate / 10));  // 100 ms
  mConfigured = true;
  reset();
}

void LoudnessNormalizer::reset() {
  for (ChannelFilter& filter: mFilters) {
    filter.shelf.resetState();
    filter.highPass.resetState();
  }
  std::fill(mSegmentEnergy.begin(), mSegmentEnergy.end(), 0.0);
  mWindowSegments.clear();
  mBlockEnergies.clear();
  mSegmentPeaks.clear();
  mSegmentFrameCount = 0;
  mSegmentCount = 0;
  mCurrentSegmentPeak = 0.0f;
  mAppliedGainDb = 0.0f;
  mIntegratedLufs = 0.0f;
}

void LoudnessNormalizer::accumulate(const float sample, const int channel) noexcept {
  const size_t index = static_cast<size_t>(channel);
  ChannelFilter& filter = mFilters[index];
  const float weighted = filter.highPass.process(filter.shelf.process(sample));
  mSegmentEnergy[index] += static_cast<double>(weighted) * weighted;
  mCurrentSegmentPeak = std::max(mCurrentSegmentPeak, std::fabs(sample));
}

void LoudnessNormalizer::finishSegment() {
  double energy = 0.0;
  for (const double channelEnergy: mSegmentEnergy) {
    energy += channelEnergy * kChannelWeight;
  }
  std::fill(mSegmentEnergy.begin(), mSegmentEnergy.end(), 0.0);
  const double meanSquare = energy / static_cast<double>(mSegmentFrames);
  mWindowSegments.push_back(meanSquare);
  if (mWindowSegments.size() > 4) {
    mWindowSegments.pop_front();
  }
  if (mWindowSegments.size() == 4) {
    double windowEnergy = 0.0;
    for (const double segment: mWindowSegments) {
      windowEnergy += segment;
    }
    mBlockEnergies.push_back(windowEnergy / 4.0);
    while (mBlockEnergies.size() > kMaxBlockEnergies) {
      mBlockEnergies.pop_front();
    }
  }
  mSegmentPeaks.push_back(mCurrentSegmentPeak);
  if (mSegmentPeaks.size() > 10) {
    mSegmentPeaks.pop_front();
  }
  mCurrentSegmentPeak = 0.0f;
  mSegmentFrameCount = 0;
  ++mSegmentCount;
  if (!mBlockEnergies.empty()) {
    mIntegratedLufs = integratedFromBlocks();
  }
  updateGain();
}

float LoudnessNormalizer::integratedFromBlocks() const {
  double sum = 0.0;
  size_t count = 0;
  for (const double energy: mBlockEnergies) {
    if (energy <= 0.0) continue;
    const double loudness = -0.691 + 10.0 * std::log10(energy);
    if (loudness > kAbsoluteGateLufs) {
      sum += energy;
      ++count;
    }
  }
  if (count == 0) {
    return 0.0f;
  }
  const double ungated = -0.691 + 10.0 * std::log10(sum / static_cast<double>(count));
  const double relativeGate = ungated - kRelativeGateLu;
  double gatedSum = 0.0;
  size_t gatedCount = 0;
  for (const double energy: mBlockEnergies) {
    if (energy <= 0.0) continue;
    const double loudness = -0.691 + 10.0 * std::log10(energy);
    if (loudness > kAbsoluteGateLufs && loudness > relativeGate) {
      gatedSum += energy;
      ++gatedCount;
    }
  }
  if (gatedCount == 0) {
    return static_cast<float>(ungated);
  }
  const double meanSquare = gatedSum / static_cast<double>(gatedCount);
  return static_cast<float>(-0.691 + 10.0 * std::log10(meanSquare));
}

void LoudnessNormalizer::updateGain() {
  if (mSegmentCount < kMinimumSegments || mIntegratedLufs <= -100.0f) {
    return;
  }
  double desiredDb = static_cast<double>(mTargetLufs) - mIntegratedLufs;
  desiredDb = std::clamp(desiredDb, -static_cast<double>(mMaxGainDb),
    static_cast<double>(mMaxGainDb));
  // Keep a peak guard: the gain may not push the loudest recent sample over the ceiling. A short
  // window is enough to catch a transient before the slow gain smoothing would respond to it.
  float peak = 0.0f;
  for (const float recent: mSegmentPeaks) {
    peak = std::max(peak, recent);
  }
  if (peak > static_cast<float>(kPeakCeiling)) {
    const double peakGuardDb = 20.0 * std::log10(kPeakCeiling / static_cast<double>(peak));
    desiredDb = std::min(desiredDb, peakGuardDb);
  }
  const double smoothing = 1.0 - std::exp(-0.1 / kGainSmoothingSeconds);
  mAppliedGainDb = static_cast<float>(mAppliedGainDb +
    (desiredDb - mAppliedGainDb) * smoothing);
}

void LoudnessNormalizer::process(int16_t* const samples, const size_t frameCount) {
  if (!mConfigured || !mEnabled || samples == nullptr) {
    return;
  }
  const int channels = mChannelCount;
  const float gain = std::pow(10.0f, mAppliedGainDb / 20.0f);
  for (size_t frame = 0; frame < frameCount; ++frame) {
    for (int channel = 0; channel < channels; ++channel) {
      const size_t index = frame * static_cast<size_t>(channels) + static_cast<size_t>(channel);
      const float sample = static_cast<float>(samples[index]) / 32768.0f;
      accumulate(sample, channel);
      const long scaled = std::lround(static_cast<double>(sample) * gain * 32768.0);
      samples[index] = static_cast<int16_t>(std::clamp<long>(scaled, -32768, 32767));
    }
    if (++mSegmentFrameCount >= mSegmentFrames) {
      finishSegment();
    }
  }
}

void LoudnessNormalizer::process(float* const samples, const size_t frameCount) {
  if (!mConfigured || !mEnabled || samples == nullptr) {
    return;
  }
  const int channels = mChannelCount;
  const float gain = std::pow(10.0f, mAppliedGainDb / 20.0f);
  for (size_t frame = 0; frame < frameCount; ++frame) {
    for (int channel = 0; channel < channels; ++channel) {
      const size_t index = frame * static_cast<size_t>(channels) + static_cast<size_t>(channel);
      const float sample = samples[index];
      accumulate(sample, channel);
      samples[index] = std::clamp(sample * gain, -1.0f, 1.0f);
    }
    if (++mSegmentFrameCount >= mSegmentFrames) {
      finishSegment();
    }
  }
}

} // namespace coral
