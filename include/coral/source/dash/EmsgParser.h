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
#ifndef CORAL_PLAYBACK_SOURCE_DASH_EMSG_PARSER_H
#define CORAL_PLAYBACK_SOURCE_DASH_EMSG_PARSER_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coral {

/** One in-band DASH `emsg` event. */
struct EmsgEvent final {
  std::string schemeIdUri;
  std::string value;
  int64_t presentationTimeUs = 0;
  int64_t durationUs = 0;
  uint32_t id = 0;
  std::string messageData;
};

/**
 * Parser for ISO-BMFF `emsg` boxes (DASH in-band events).
 *
 * <p>Counterpart of the event parsing in ExoPlayer's {@code PlayerEmsgHandler}. Only the box payload
 * is parsed here; a media source decides when the event is emitted.
 */
class EmsgParser final {
public:
  /** Parses one `emsg` box payload, accepting both version 0 and version 1. */
  [[nodiscard]] static std::vector<EmsgEvent> parse(const uint8_t* data, size_t size) {
    std::vector<EmsgEvent> events;
    if (data == nullptr || size < 12) {
      return events;
    }
    size_t position = 0;
    auto readUint32 = [&](uint32_t& value) {
      if (position + 4 > size) return false;
      value = (static_cast<uint32_t>(data[position]) << 24) |
              (static_cast<uint32_t>(data[position + 1]) << 16) |
              (static_cast<uint32_t>(data[position + 2]) << 8) |
              static_cast<uint32_t>(data[position + 3]);
      position += 4;
      return true;
    };
    auto readUint64 = [&](uint64_t& value) {
      if (position + 8 > size) return false;
      value = 0;
      for (int i = 0; i < 8; ++i) {
        value = (value << 8) | data[position + static_cast<size_t>(i)];
      }
      position += 8;
      return true;
    };
    auto readString = [&](std::string& value) {
      const size_t end = [&] {
        size_t i = position;
        while (i < size && data[i] != 0) ++i;
        return i;
      }();
      if (end >= size) return false;
      value.assign(reinterpret_cast<const char*>(data + position), end - position);
      position = end + 1;
      return true;
    };
    const uint32_t version = data[position];
    position += 4;
    EmsgEvent event;
    if (version == 0) {
      uint32_t timescale = 0;
      uint32_t presentationTimeDelta = 0;
      uint32_t duration = 0;
      uint32_t id = 0;
      if (!readString(event.schemeIdUri) || !readString(event.value) ||
          !readUint32(timescale) || !readUint32(presentationTimeDelta) ||
          !readUint32(duration) || !readUint32(id)) {
        return events;
      }
      if (timescale == 0) {
        return events;
      }
      event.presentationTimeUs =
          static_cast<int64_t>(presentationTimeDelta) * 1'000'000 / timescale;
      event.durationUs = static_cast<int64_t>(duration) * 1'000'000 / timescale;
      event.id = id;
    } else {
      uint32_t timescale = 0;
      uint64_t presentationTime = 0;
      uint32_t duration = 0;
      uint32_t id = 0;
      if (!readUint32(timescale) || !readUint64(presentationTime) ||
          !readUint32(duration) || !readUint32(id)) {
        return events;
      }
      event.presentationTimeUs = static_cast<int64_t>(presentationTime) * 1'000'000 / timescale;
      event.durationUs = static_cast<int64_t>(duration) * 1'000'000 / timescale;
      event.id = id;
      if (!readString(event.schemeIdUri) || !readString(event.value)) {
        return events;
      }
    }
    if (position < size) {
      event.messageData.assign(reinterpret_cast<const char*>(data + position), size - position);
    }
    events.push_back(std::move(event));
    return events;
  }
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_DASH_EMSG_PARSER_H
