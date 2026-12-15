/*
 * Copyright (C) 2023 The Coral Project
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

#ifndef CORAL_PLAYBACK_TIMED_FORMAT_QUEUE_H
#define CORAL_PLAYBACK_TIMED_FORMAT_QUEUE_H

#include <coral/media/Format.h>

#include <deque>
#include <memory>

namespace coral {

class TimedFormatQueue final {
public:
  void clear();

  void add(int64_t positionUs, const std::shared_ptr<MediaFormat>& format);

  std::shared_ptr<MediaFormat> pollFloor(int64_t positionUs);

private:
  struct TimedValueHolder {
    int64_t positionUs;
    std::shared_ptr<MediaFormat> mediaFormat;

    explicit TimedValueHolder(const int64_t positionUs,
        const std::shared_ptr<MediaFormat>& mediaFormat) noexcept
        : positionUs(positionUs),
          mediaFormat(mediaFormat) {}
  };

  std::deque<std::unique_ptr<TimedValueHolder>> mTimedQueues;
};

} // namespace coral

#endif // CORAL_PLAYBACK_TIMED_FORMAT_QUEUE_H
