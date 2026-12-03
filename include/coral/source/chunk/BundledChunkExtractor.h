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
#ifndef CORAL_PLAYBACK_SOURCE_CHUNK_BUNDLED_CHUNK_EXTRACTOR_H
#define CORAL_PLAYBACK_SOURCE_CHUNK_BUNDLED_CHUNK_EXTRACTOR_H

#include <coral/source/chunk/ChunkExtractor.h>

#include <memory>

namespace coral {

class DefaultProgressiveMediaExtractor;

/**
 * Adapter from Coral's progressive extractor to the chunk layer.
 *
 * <p>Counterpart of ExoPlayer's {@code BundledChunkExtractor}. The first implementation owns a
 * {@link DefaultProgressiveMediaExtractor}: the first {@link #read} sniffes the chunk, then every
 * read is forwarded to that extractor. A later revision can wrap a platform extractor as well.
 */
class BundledChunkExtractor final : public ChunkExtractor {
public:
  explicit BundledChunkExtractor(int fileType = -1);
  ~BundledChunkExtractor() override;

  BundledChunkExtractor(const BundledChunkExtractor&) = delete;
  BundledChunkExtractor& operator=(const BundledChunkExtractor&) = delete;

  void init(AVExtractorOutput& output,
      int64_t startTimeUs,
      int64_t endTimeUs) override;
  bool read(AVExtractorInput& input) override;
  bool seek(long position, int64_t timeUs) override;
  void release() override;

private:
  std::unique_ptr<DefaultProgressiveMediaExtractor> extractor_;
  AVExtractorOutput* output_ = nullptr;
  bool initialized_ = false;
  bool sniffed_ = false;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_CHUNK_BUNDLED_CHUNK_EXTRACTOR_H
