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
#ifndef CORAL_PLAYBACK_SOURCE_CHUNK_CHUNK_EXTRACTOR_H
#define CORAL_PLAYBACK_SOURCE_CHUNK_CHUNK_EXTRACTOR_H

#include <coral/extractor/Extractor.h>
#include <coral/extractor/ExtractorInput.h>

#include <coral/media/Definitions.h>

namespace coral {

/**
 * Demuxes the bytes of a media chunk into its tracks.
 *
 * <p>This is the seam between the chunk layer and Coral's existing extractor module. The first
 * implementation will adapt {@code DefaultProgressiveMediaExtractor}; the HLS/DASH/Smooth chunk
 * sources should not depend on the concrete extractor.
 */
class ChunkExtractor {
public:
  virtual ~ChunkExtractor() = default;

  /**
   * Initializes the extractor for one chunk.
   *
   * @param output Receives the tracks declared by the container.
   * @param startTimeUs The inclusive start of the output window, or
   *        {@link Definitions::kTimeUnset}.
   * @param endTimeUs The exclusive end of the output window, or
   *        {@link Definitions::kTimeUnset}.
   */
  virtual void init(AVExtractorOutput& output,
      int64_t startTimeUs,
      int64_t endTimeUs) = 0;

  /**
   * Reads the next portion of the chunk.
   *
   * @return true when the input has more data, false at the end of the chunk.
   */
  virtual bool read(AVExtractorInput& input) = 0;

  /** Seeks the shared extractor before a new chunk load; false when unsupported. */
  virtual bool seek(long position, int64_t timeUs) {
    static_cast<void>(position);
    static_cast<void>(timeUs);
    return false;
  }

  virtual void release() = 0;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_CHUNK_CHUNK_EXTRACTOR_H
