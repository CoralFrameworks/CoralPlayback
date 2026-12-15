#include <coral/source/dash/EventSampleStream.h>

#include <algorithm>
#include <cstring>
#include <utility>

namespace coral {

EventSampleStream::EventSampleStream(std::vector<DashEvent> events,
    std::shared_ptr<MediaFormat> format)
    : events_(std::move(events)), format_(std::move(format)) {
  if (format_ == nullptr) {
    format_ = MediaFormat::CreateSubtitleFormat("application/emsg");
    format_->setId(0);
  }
  std::stable_sort(events_.begin(), events_.end(),
      [](const DashEvent& left, const DashEvent& right) {
        return left.presentationTimeUs < right.presentationTimeUs;
      });
}

bool EventSampleStream::isReady() const {
  return !formatSent_ || index_ < events_.size();
}

SampleStream::ReadDataResult EventSampleStream::readData(
    FormatHolder& formatHolder,
    AVPacketBuffer* packetBuffer,
    const bool formatRequired) {
  if (!formatSent_ || formatRequired) {
    formatHolder.format = format_;
    formatSent_ = true;
    return ReadDataResult::kResultFormatRead;
  }
  if (index_ >= events_.size()) {
    packetBuffer->setFlags(AVBufferFlags::kEndOfStream);
    return ReadDataResult::kResultBufferRead;
  }
  const auto& event = events_[index_++];
  const size_t size = event.messageData.size();
  packetBuffer->ensureSpaceForWrite(size);
  std::memcpy(packetBuffer->array(), event.messageData.data(), size);
  packetBuffer->data()->limit(size);
  packetBuffer->data()->position(0);
  packetBuffer->timeUs(event.presentationTimeUs);
  packetBuffer->addFlag(AVBufferFlags::kKeyFrame);
  return ReadDataResult::kResultBufferRead;
}

int EventSampleStream::skipData(const int64_t positionUs) {
  int skipped = 0;
  while (index_ < events_.size() && events_[index_].presentationTimeUs < positionUs) {
    ++index_;
    ++skipped;
  }
  return skipped;
}

void EventSampleStream::seekTo(const int64_t positionUs) {
  index_ = 0;
  while (index_ < events_.size() && events_[index_].presentationTimeUs < positionUs) {
    ++index_;
  }
}

} // namespace coral
