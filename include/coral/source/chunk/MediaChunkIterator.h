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
#ifndef CORAL_PLAYBACK_SOURCE_CHUNK_MEDIA_CHUNK_ITERATOR_H
#define CORAL_PLAYBACK_SOURCE_CHUNK_MEDIA_CHUNK_ITERATOR_H

#include <cstdint>
#include <utility>
#include <vector>

namespace coral {

/**
 * C++ counterpart of ExoPlayer's {@code MediaChunkIterator}.
 *
 * <p>A chunk source exposes the time/index range of its media chunks through this iterator so a
 * caller can inspect the upcoming chunks without loading them.
 */
class MediaChunkIterator {
public:
  virtual ~MediaChunkIterator() = default;

  [[nodiscard]] virtual bool isEnd() const = 0;
  virtual void next() = 0;
  [[nodiscard]] virtual int64_t getChunkIndex() const = 0;
  [[nodiscard]] virtual int64_t getStartTimeUs() const = 0;
  [[nodiscard]] virtual int64_t getEndTimeUs() const = 0;

  /** The shared empty iterator. */
  [[nodiscard]] static const MediaChunkIterator& empty();
};

/** An iterator over an in-memory list of chunk time ranges. */
class VectorMediaChunkIterator final : public MediaChunkIterator {
public:
  VectorMediaChunkIterator(std::vector<int64_t> startTimesUs,
      std::vector<int64_t> endTimesUs)
      : startTimesUs_(std::move(startTimesUs)), endTimesUs_(std::move(endTimesUs)) {
  }

  [[nodiscard]] bool isEnd() const override {
    return index_ >= startTimesUs_.size() || index_ >= endTimesUs_.size();
  }

  void next() override {
    if (!isEnd()) {
      ++index_;
    }
  }

  [[nodiscard]] int64_t getChunkIndex() const override {
    return static_cast<int64_t>(index_);
  }

  [[nodiscard]] int64_t getStartTimeUs() const override {
    return isEnd() ? 0 : startTimesUs_[index_];
  }

  [[nodiscard]] int64_t getEndTimeUs() const override {
    return isEnd() ? 0 : endTimesUs_[index_];
  }

private:
  std::vector<int64_t> startTimesUs_;
  std::vector<int64_t> endTimesUs_;
  size_t index_ = 0;
};

class EmptyMediaChunkIterator final : public MediaChunkIterator {
public:
  [[nodiscard]] bool isEnd() const override { return true; }
  void next() override {}
  [[nodiscard]] int64_t getChunkIndex() const override { return 0; }
  [[nodiscard]] int64_t getStartTimeUs() const override { return 0; }
  [[nodiscard]] int64_t getEndTimeUs() const override { return 0; }
};

inline const MediaChunkIterator& MediaChunkIterator::empty() {
  static const EmptyMediaChunkIterator iterator;
  return iterator;
}

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_CHUNK_MEDIA_CHUNK_ITERATOR_H
