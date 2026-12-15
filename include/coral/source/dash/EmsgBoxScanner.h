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
#ifndef CORAL_PLAYBACK_SOURCE_DASH_EMSG_BOX_SCANNER_H
#define CORAL_PLAYBACK_SOURCE_DASH_EMSG_BOX_SCANNER_H

#include <coral/source/dash/EmsgParser.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coral {

/** Incrementally extracts `emsg` boxes from a byte stream split across reads. */
class EmsgBoxScanner final {
public:
  std::vector<EmsgEvent> feed(const uint8_t* data, size_t size) {
    std::vector<EmsgEvent> events;
    if (data != nullptr && size > 0) {
      buffer_.insert(buffer_.end(), data, data + size);
    }
    size_t offset = 0;
    while (buffer_.size() - offset >= 8) {
      const uint32_t boxSize =
          (static_cast<uint32_t>(buffer_[offset]) << 24) |
          (static_cast<uint32_t>(buffer_[offset + 1]) << 16) |
          (static_cast<uint32_t>(buffer_[offset + 2]) << 8) |
          static_cast<uint32_t>(buffer_[offset + 3]);
      if (boxSize < 8 || buffer_.size() - offset < boxSize) {
        break;
      }
      const std::string type(reinterpret_cast<const char*>(buffer_.data() + offset + 4), 4);
      if (type == "emsg") {
        auto parsed = EmsgParser::parse(buffer_.data() + offset + 8, boxSize - 8);
        events.insert(events.end(), parsed.begin(), parsed.end());
      }
      offset += boxSize;
    }
    if (offset > 0) {
      buffer_.erase(buffer_.begin(), buffer_.begin() + static_cast<std::ptrdiff_t>(offset));
    }
    return events;
  }

  void reset() { buffer_.clear(); }

private:
  std::vector<uint8_t> buffer_;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_DASH_EMSG_BOX_SCANNER_H
