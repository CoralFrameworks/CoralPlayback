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
#ifndef CORAL_PLAYBACK_SOURCE_DASH_PLAYER_EMSG_HANDLER_H
#define CORAL_PLAYBACK_SOURCE_DASH_PLAYER_EMSG_HANDLER_H

#include <coral/source/dash/EmsgParser.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <unordered_set>
#include <utility>
#include <vector>

namespace coral {

/**
 * Receives in-band `emsg` boxes and forwards their events.
 *
 * <p>Counterpart of ExoPlayer's `PlayerEmsgHandler`. The handler is deliberately transport neutral:
 * a source calls {@link onEmsgBox} with the box payload; the player supplies the callback that
 * turns it into application events.
 */
class PlayerEmsgHandler final {
public:
  using Callback = std::function<void(const EmsgEvent&)>;

  explicit PlayerEmsgHandler(Callback callback = {})
      : callback_(std::move(callback)) {
  }

  void setCallback(Callback callback) { callback_ = std::move(callback); }

  void onEmsgBox(const uint8_t* data, size_t size) {
    for (const auto& event : EmsgParser::parse(data, size)) {
      onEvent(event);
    }
  }

  void onEvent(const EmsgEvent& event) {
    if (event.id != 0 && deliveredIds_.count(event.id) != 0) {
      return;
    }
    if (event.id != 0) {
      deliveredIds_.insert(event.id);
    }
    events_.push_back(event);
    if (callback_) {
      callback_(events_.back());
    }
  }

  /** Adds manifest EventStream entries, de-duplicating them by event id. */
  void onManifestEvents(const std::vector<EmsgEvent>& manifestEvents) {
    for (const auto& event : manifestEvents) {
      if (manifestIds_.count(event.id) != 0) {
        continue;
      }
      manifestIds_.insert(event.id);
      onEvent(event);
    }
  }

  /** Queues manifest events until the playback position reaches their presentation time. */
  void scheduleManifestEvents(const std::vector<EmsgEvent>& manifestEvents) {
    std::lock_guard<std::mutex> lock(pendingMutex_);
    for (const auto& event : manifestEvents) {
      if (manifestIds_.count(event.id) != 0) {
        continue;
      }
      manifestIds_.insert(event.id);
      pending_.push_back(event);
    }
  }

  /** Emits queued manifest events whose presentation time is at or before the position. */
  void onPlaybackPosition(int64_t positionUs) {
    std::vector<EmsgEvent> due;
    {
      std::lock_guard<std::mutex> lock(pendingMutex_);
      auto iterator = pending_.begin();
      while (iterator != pending_.end()) {
        if (iterator->presentationTimeUs <= positionUs) {
          due.push_back(*iterator);
          iterator = pending_.erase(iterator);
        } else {
          ++iterator;
        }
      }
    }
    for (const auto& event : due) {
      onEvent(event);
    }
  }

  [[nodiscard]] const std::vector<EmsgEvent>& getEvents() const { return events_; }

  void reset() { events_.clear(); }

private:
  Callback callback_;
  std::vector<EmsgEvent> events_;
  std::unordered_set<uint32_t> manifestIds_;
  std::unordered_set<uint32_t> deliveredIds_;
  std::mutex pendingMutex_;
  std::vector<EmsgEvent> pending_;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_DASH_PLAYER_EMSG_HANDLER_H
