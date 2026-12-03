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
#ifndef CORAL_PLAYBACK_SOURCE_HLS_HLS_TIMESTAMP_ADJUSTER_PROVIDER_H
#define CORAL_PLAYBACK_SOURCE_HLS_HLS_TIMESTAMP_ADJUSTER_PROVIDER_H

#include <coral/source/chunk/TimestampAdjuster.h>

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>

namespace coral {

/**
 * Provides one shared {@link TimestampAdjuster} per HLS discontinuity sequence.
 *
 * <p>Counterpart of ExoPlayer's {@code TimestampAdjusterProvider}. Chunks that share a
 * discontinuity sequence must share the adjuster so its first sample establishes one offset for
 * all variants in that discontinuity.
 */
class HlsTimestampAdjusterProvider final {
public:
  [[nodiscard]] std::shared_ptr<TimestampAdjuster> getAdjuster(int64_t discontinuitySequence);

  /** Removes all adjusters, e.g. when the source is reset. */
  void reset();

  [[nodiscard]] size_t size() const;

private:
  mutable std::mutex mutex_;
  std::map<int64_t, std::shared_ptr<TimestampAdjuster>> adjusters_;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_HLS_HLS_TIMESTAMP_ADJUSTER_PROVIDER_H
