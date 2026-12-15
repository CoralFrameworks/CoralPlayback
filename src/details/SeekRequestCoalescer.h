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

#ifndef CORAL_PLAYBACK_DETAILS_SEEK_REQUEST_COALESCER_H
#define CORAL_PLAYBACK_DETAILS_SEEK_REQUEST_COALESCER_H

#include <cstdint>
#include <mutex>

namespace coral {

/**
 * Coalesces high-frequency position seeks into one pending request.
 *
 * <p>A seek bar sends a position for every pointer move. Starting a full seek for each one makes the
 * player reset the loader and the video decoder faster than they can produce a frame, so the picture
 * never catches up. The player keeps only the newest target instead: the application thread stores
 * the position and posts a seek message only when no message is pending, and the playback thread
 * takes the newest target when it handles the message.
 *
 * <p>This is the seek-request/seek-position pair ExoPlayer's scrubbing path uses. A request that
 * arrives while the playback thread is already applying a seek is not lost: it becomes the next
 * pending request, because the slot is cleared before the seek starts.
 *
 * <p>Thread safety: `request()` is called from the application thread and `take()` from the playback
 * thread; both may run concurrently.
 */
class SeekRequestCoalescer final {
public:
  /**
   * Stores a seek target.
   *
   * @return true when the caller must post a seek message, false when one is already pending and the
   *     stored target will be picked up by it.
   */
  bool request(int64_t positionUs) {
    const std::lock_guard<std::mutex> lock(mutex_);
    pendingPositionUs_ = positionUs;
    ++requestedCount_;
    if (queued_) {
      return false;
    }
    queued_ = true;
    return true;
  }

  /**
   * Takes the newest target and clears the pending slot.
   *
   * @return true when a target was pending and is written to @p positionUs.
   */
  bool take(int64_t& positionUs) {
    const std::lock_guard<std::mutex> lock(mutex_);
    if (!queued_) {
      return false;
    }
    positionUs = pendingPositionUs_;
    queued_ = false;
    ++appliedCount_;
    return true;
  }

  /** Whether a target is waiting to be taken by the playback thread. */
  [[nodiscard]] bool hasPending() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return queued_;
  }

  [[nodiscard]] uint64_t requestedCount() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return requestedCount_;
  }

  [[nodiscard]] uint64_t appliedCount() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return appliedCount_;
  }

private:
  mutable std::mutex mutex_;
  int64_t pendingPositionUs_ = 0;
  bool queued_ = false;
  uint64_t requestedCount_ = 0;
  uint64_t appliedCount_ = 0;
};

} // namespace coral

#endif // CORAL_PLAYBACK_DETAILS_SEEK_REQUEST_COALESCER_H
