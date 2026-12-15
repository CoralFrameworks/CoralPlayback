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
#include <coral/source/chunk/MultiStreamChunkMediaPeriod.h>

#include <coral/source/dash/EventSampleStream.h>

#include <algorithm>
#include <utility>

namespace coral {

class MultiStreamChunkMediaPeriod::ChildCallback final : public MediaPeriod::Callback {
public:
  ChildCallback(std::weak_ptr<MultiStreamChunkMediaPeriod> parent, size_t index)
      : parent_(std::move(parent)), index_(index) {
  }

  void onPrepared(const std::shared_ptr<MediaPeriod>&) override {
    if (auto parent = parent_.lock()) {
      parent->onChildPrepared(index_);
    }
  }

  void onContinueLoadingRequested(const std::shared_ptr<MediaPeriod>&) override {
    if (auto parent = parent_.lock()) {
      parent->onChildContinueLoading();
    }
  }

private:
  std::weak_ptr<MultiStreamChunkMediaPeriod> parent_;
  size_t index_;
};

MultiStreamChunkMediaPeriod::MultiStreamChunkMediaPeriod(
    std::vector<ChunkMediaStream> streams,
    std::shared_ptr<Allocator> allocator,
    std::vector<EventMediaStream> eventStreams)
    : allocator_(std::move(allocator)),
      eventStreams_(std::move(eventStreams)) {
  groups_.reserve(streams.size());
  children_.reserve(streams.size());
  childCallbacks_.reserve(streams.size());
  for (auto& stream : streams) {
    if (stream.trackGroup == nullptr) {
      continue;
    }
    groups_.push_back(stream.trackGroup);
    auto child = std::make_shared<ChunkMediaPeriod>(stream.chunkSource,
        stream.mediaType, allocator_, stream.trackGroup, stream.drmSessionManager,
        std::move(stream.drmInitData));
    children_.push_back(std::move(child));
  }
  for (const auto& eventStream : eventStreams_) {
    if (eventStream.trackGroup != nullptr) {
      groups_.push_back(eventStream.trackGroup);
    }
  }
  trackGroups_ = std::make_shared<TrackGroupArray>(groups_);
}

MultiStreamChunkMediaPeriod::~MultiStreamChunkMediaPeriod() {
  release();
}

void MultiStreamChunkMediaPeriod::prepare(Callback* callback, const int64_t positionUs) {
  callback_ = callback;
  if (prepared_) {
    if (callback_ != nullptr) {
      callback_->onPrepared(shared_from_this());
    }
    return;
  }
  if (children_.empty()) {
    prepared_ = true;
    if (callback_ != nullptr) {
      callback_->onPrepared(shared_from_this());
    }
    return;
  }
  if (childCallbacks_.size() != children_.size()) {
    childCallbacks_.clear();
    for (size_t i = 0; i < children_.size(); ++i) {
      childCallbacks_.push_back(std::make_shared<ChildCallback>(weak_from_this(), i));
    }
  }
  for (size_t i = 0; i < children_.size(); ++i) {
    children_[i]->prepare(childCallbacks_[i].get(), positionUs);
  }
}

void MultiStreamChunkMediaPeriod::onChildPrepared(const size_t) {
  ++preparedChildren_;
  if (prepared_ || preparedChildren_ < children_.size()) {
    return;
  }
  prepared_ = true;
  if (callback_ != nullptr) {
    callback_->onPrepared(shared_from_this());
  }
}

void MultiStreamChunkMediaPeriod::onChildContinueLoading() {
  if (callback_ != nullptr) {
    callback_->onContinueLoadingRequested(shared_from_this());
  }
}

void MultiStreamChunkMediaPeriod::release() {
  callback_ = nullptr;
  for (auto& child : children_) {
    child->release();
  }
  children_.clear();
  childCallbacks_.clear();
  groups_.clear();
  trackGroups_.reset();
  preparedChildren_ = 0;
  prepared_ = false;
}

const std::shared_ptr<TrackGroupArray>& MultiStreamChunkMediaPeriod::getTrackGroups() const {
  static const auto empty = std::make_shared<TrackGroupArray>();
  return trackGroups_ != nullptr ? trackGroups_ : empty;
}

int64_t MultiStreamChunkMediaPeriod::selectTracks(
    const std::vector<std::shared_ptr<TrackSelection>>& selections,
    const std::vector<bool>& mayRetainStreamFlags,
    std::vector<std::shared_ptr<SampleStream>>& streams,
    std::vector<bool>& streamResetFlags,
    const int64_t positionUs) {
  streams.assign(selections.size(), nullptr);
  streamResetFlags.assign(selections.size(), false);
  for (size_t selectionIndex = 0; selectionIndex < selections.size(); ++selectionIndex) {
    if (selections[selectionIndex] == nullptr) {
      continue;
    }
    for (size_t childIndex = 0; childIndex < children_.size(); ++childIndex) {
      if (groups_[childIndex] != selections[selectionIndex]->getTrackGroup()) {
        continue;
      }
      const bool retain = selectionIndex < mayRetainStreamFlags.size() &&
          mayRetainStreamFlags[selectionIndex];
      if (retain && children_[childIndex]->getStream() != nullptr) {
        streams[selectionIndex] = children_[childIndex]->getStream();
        break;
      }
      std::vector<std::shared_ptr<TrackSelection>> oneSelection{
          selections[selectionIndex]};
      std::vector<bool> oneRetain{retain};
      std::vector<std::shared_ptr<SampleStream>> childStreams;
      std::vector<bool> childReset;
      children_[childIndex]->selectTracks(oneSelection, oneRetain, childStreams,
          childReset, positionUs);
      if (!childStreams.empty()) {
        streams[selectionIndex] = childStreams.front();
        streamResetFlags[selectionIndex] = true;
      }
      break;
    }
    if (streams[selectionIndex] == nullptr) {
      for (const auto& eventStream : eventStreams_) {
        if (eventStream.trackGroup == selections[selectionIndex]->getTrackGroup() &&
            eventStream.stream != nullptr) {
          streams[selectionIndex] = eventStream.stream;
          streamResetFlags[selectionIndex] = true;
          break;
        }
      }
    }
  }
  return positionUs;
}

void MultiStreamChunkMediaPeriod::discardBuffer(const int64_t positionUs,
    const bool toKeyframe) {
  for (auto& child : children_) {
    child->discardBuffer(positionUs, toKeyframe);
  }
  for (const auto& eventStream : eventStreams_) {
    if (eventStream.stream != nullptr) {
      eventStream.stream->skipData(positionUs);
    }
  }
}

int64_t MultiStreamChunkMediaPeriod::readDiscontinuity() {
  for (auto& child : children_) {
    const int64_t discontinuity = child->readDiscontinuity();
    if (discontinuity != Definitions::kTimeUnset) {
      return discontinuity;
    }
  }
  return Definitions::kTimeUnset;
}

int64_t MultiStreamChunkMediaPeriod::seekToUs(const int64_t positionUs) {
  int64_t result = positionUs;
  for (auto& child : children_) {
    result = child->seekToUs(positionUs);
  }
  for (const auto& eventStream : eventStreams_) {
    if (eventStream.stream != nullptr) {
      eventStream.stream->seekTo(positionUs);
    }
  }
  return result;
}

int64_t MultiStreamChunkMediaPeriod::getAdjustedSeekPositionUs(
    const int64_t positionUs, const SeekParameters& seekParameters) {
  int64_t result = positionUs;
  for (auto& child : children_) {
    result = child->getAdjustedSeekPositionUs(positionUs, seekParameters);
  }
  return result;
}

int64_t MultiStreamChunkMediaPeriod::getBufferedPositionUs() {
  int64_t buffered = 0;
  for (auto& child : children_) {
    buffered = std::max(buffered, child->getBufferedPositionUs());
  }
  return buffered;
}

int64_t MultiStreamChunkMediaPeriod::getNextLoadPositionUs() {
  int64_t next = Definitions::kTimeUnset;
  for (auto& child : children_) {
    const int64_t position = child->getNextLoadPositionUs();
    if (position != Definitions::kTimeUnset) {
      next = next == Definitions::kTimeUnset ? position : std::min(next, position);
    }
  }
  return next == Definitions::kTimeUnset ? 0 : next;
}

bool MultiStreamChunkMediaPeriod::continueLoading(const int64_t positionUs) {
  bool loading = false;
  for (auto& child : children_) {
    loading = child->continueLoading(positionUs) || loading;
  }
  return loading;
}

bool MultiStreamChunkMediaPeriod::isLoading() {
  return std::any_of(children_.begin(), children_.end(),
      [](const std::shared_ptr<ChunkMediaPeriod>& child) { return child->isLoading(); });
}

void MultiStreamChunkMediaPeriod::reevaluateBuffer(const int64_t positionUs) {
  for (auto& child : children_) {
    child->reevaluateBuffer(positionUs);
  }
}

} // namespace coral
