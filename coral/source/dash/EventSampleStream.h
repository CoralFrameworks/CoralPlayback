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
#ifndef CORAL_PLAYBACK_SOURCE_DASH_EVENT_SAMPLE_STREAM_H
#define CORAL_PLAYBACK_SOURCE_DASH_EVENT_SAMPLE_STREAM_H

#include <coral/source/SampleStream.h>
#include <coral/source/dash/DashManifest.h>

#include <memory>
#include <vector>

namespace coral {

/**
 * A SampleStream over DASH EventStream events.
 *
 * <p>Counterpart of ExoPlayer's {@code EventSampleStream}: each event becomes one text sample at
 * its presentation time. This lets manifest events participate in normal track selection instead
 * of being dispatched only from the chunk loader.
 */
class EventSampleStream final : public SampleStream {
public:
  EventSampleStream(std::vector<DashEvent> events,
      std::shared_ptr<MediaFormat> format = nullptr);

  [[nodiscard]] MediaType getMediaType() const override {
    return MediaType::kMediaTypeSubtitle;
  }
  [[nodiscard]] bool isReady() const override;
  ReadDataResult readData(FormatHolder& formatHolder,
      AVPacketBuffer* packetBuffer,
      bool formatRequired) override;
  int skipData(int64_t positionUs) override;
  void seekTo(int64_t positionUs);

  [[nodiscard]] const std::shared_ptr<MediaFormat>& getFormat() const { return format_; }

private:
  std::vector<DashEvent> events_;
  std::shared_ptr<MediaFormat> format_;
  size_t index_ = 0;
  bool formatSent_ = false;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_DASH_EVENT_SAMPLE_STREAM_H
