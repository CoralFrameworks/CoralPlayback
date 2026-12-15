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
#include "DashLiveMediaSource.h"

#include <coral/source/MergingMediaSource.h>

#include <algorithm>
#include <chrono>
#include <map>
#include <utility>

namespace coral {
namespace {

int64_t systemNowMs() {
  return std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::system_clock::now().time_since_epoch()).count();
}

class DashLiveMediaPeriod final : public MediaPeriod,
                                  public std::enable_shared_from_this<DashLiveMediaPeriod> {
public:
  DashLiveMediaPeriod(std::weak_ptr<DashLiveMediaSource> source,
      std::shared_ptr<MediaPeriod> child)
      : source_(std::move(source)), child_(std::move(child)) {}

  void prepare(Callback* callback, int64_t positionUs) override {
    callback_ = callback;
    childCallback_.owner = this;
    child_->prepare(&childCallback_, positionUs);
  }

  void release() override {
    callback_ = nullptr;
    child_->release();
  }

  void maybeThrowPrepareError() override { child_->maybeThrowPrepareError(); }

  [[nodiscard]] std::string getPrepareError() const override {
    return child_->getPrepareError();
  }

  [[nodiscard]] const std::shared_ptr<TrackGroupArray>& getTrackGroups() const override {
    return child_->getTrackGroups();
  }

  int64_t selectTracks(const std::vector<std::shared_ptr<TrackSelection>>& selections,
      const std::vector<bool>& mayRetainStreamFlags,
      std::vector<std::shared_ptr<SampleStream>>& streams,
      std::vector<bool>& streamResetFlags,
      int64_t positionUs) override {
    return child_->selectTracks(selections, mayRetainStreamFlags, streams, streamResetFlags,
        positionUs);
  }

  void discardBuffer(int64_t positionUs, bool toKeyframe) override {
    child_->discardBuffer(positionUs, toKeyframe);
  }

  int64_t readDiscontinuity() override { return child_->readDiscontinuity(); }

  int64_t seekToUs(int64_t positionUs) override { return child_->seekToUs(positionUs); }

  int64_t getAdjustedSeekPositionUs(int64_t positionUs,
      const SeekParameters& seekParameters) override {
    return child_->getAdjustedSeekPositionUs(positionUs, seekParameters);
  }

  int64_t getBufferedPositionUs() override { return child_->getBufferedPositionUs(); }

  int64_t getNextLoadPositionUs() override {
    const int64_t next = child_->getNextLoadPositionUs();
    auto source = source_.lock();
    if (source != nullptr) {
      source->refreshIfNeeded();
      if (next == Definitions::kTimeEndOfSource && source->isDynamic()) {
        return child_->getBufferedPositionUs() + source->getRefreshIntervalUs();
      }
    }
    return next;
  }

  bool continueLoading(int64_t positionUs) override {
    if (auto source = source_.lock()) {
      source->refreshIfNeeded();
    }
    return child_->continueLoading(positionUs);
  }

  bool isLoading() override { return child_->isLoading(); }

  void reevaluateBuffer(int64_t positionUs) override { child_->reevaluateBuffer(positionUs); }

private:
  class ChildCallback final : public MediaPeriod::Callback {
  public:
    void onPrepared(const std::shared_ptr<MediaPeriod>& mediaPeriod) override {
      static_cast<void>(mediaPeriod);
      if (owner != nullptr && owner->callback_ != nullptr) {
        owner->callback_->onPrepared(owner->shared_from_this());
      }
    }

    void onContinueLoadingRequested(const std::shared_ptr<MediaPeriod>& mediaPeriod) override {
      static_cast<void>(mediaPeriod);
      if (owner != nullptr && owner->callback_ != nullptr) {
        owner->callback_->onContinueLoadingRequested(owner->shared_from_this());
      }
    }

    DashLiveMediaPeriod* owner = nullptr;
  };

  std::weak_ptr<DashLiveMediaSource> source_;
  std::shared_ptr<MediaPeriod> child_;
  Callback* callback_ = nullptr;
  ChildCallback childCallback_;
};

} // namespace

DashLiveMediaSource::DashLiveMediaSource(std::shared_ptr<MediaItem> mediaItem,
    std::string manifestUrl,
    AVDataSourceFactory dataSourceFactory,
    std::shared_ptr<DrmSessionManager> drmSessionManager)
    : mediaItem_(std::move(mediaItem)),
      manifestUrl_(std::move(manifestUrl)),
      dataSourceFactory_(std::move(dataSourceFactory)),
      drmSessionManager_(std::move(drmSessionManager)),
      loader_(manifestUrl_, dataSourceFactory_) {
}

std::shared_ptr<MediaSource> DashLiveMediaSource::createChildSource() {
  std::map<int64_t, std::vector<DashRepresentation>> periodGroups;
  periodStarts_.clear();
  livePeriodChildren_.clear();
  for (const auto& representation : manifest_.representations) {
    periodGroups[representation.periodStartUs].push_back(representation);
  }
  for (const auto& group : periodGroups) {
    periodStarts_.push_back(group.first);
  }
  if (periodGroups.size() <= 1) {
    // Live manifests use one StreamIndex per media type. Keep them in separate periods so one
    // HLS wrapper never has to switch between an audio and a video variant.
    std::vector<std::shared_ptr<MediaSource>> sources;
    std::vector<DashRepresentation> video;
    std::vector<DashRepresentation> audio;
    std::vector<DashRepresentation> other;
    for (const auto& representation : manifest_.representations) {
      if (representation.mimeType.rfind("video/", 0) == 0) {
        video.push_back(representation);
      } else if (representation.mimeType.rfind("audio/", 0) == 0) {
        audio.push_back(representation);
      } else {
        other.push_back(representation);
      }
    }
    if (!video.empty()) {
      auto source = std::make_shared<DashPeriodMediaSource>(
          mediaItem_, std::move(video), dataSourceFactory_, drmSessionManager_, true);
      livePeriodChildren_.push_back(source);
      sources.push_back(std::move(source));
    }
    if (!audio.empty()) {
      auto source = std::make_shared<DashPeriodMediaSource>(
          mediaItem_, std::move(audio), dataSourceFactory_, drmSessionManager_, true);
      livePeriodChildren_.push_back(source);
      sources.push_back(std::move(source));
    }
    for (auto& representation : other) {
      auto source = std::make_shared<DashPeriodMediaSource>(
          mediaItem_, std::vector<DashRepresentation>{std::move(representation)},
          dataSourceFactory_, drmSessionManager_, true);
      livePeriodChildren_.push_back(source);
      sources.push_back(std::move(source));
    }
    if (sources.size() == 1) {
      return sources.front();
    }
    return std::make_shared<MergingMediaSource>(std::move(sources));
  }
  std::vector<std::shared_ptr<MediaSource>> periods;
  for (auto& group : periodGroups) {
    periods.push_back(std::make_shared<DashPeriodMediaSource>(
        mediaItem_, std::move(group.second), dataSourceFactory_, drmSessionManager_,
        manifest_.dynamic));
  }
  return std::make_shared<DashMultiPeriodMediaSource>(mediaItem_, std::move(periods));
}

void DashLiveMediaSource::prepareSourceInternal() {
  CompositeMediaSource::prepareSourceInternal();
  const auto loaded = loader_.load();
  if (!loaded.has_value() || loaded->representations.empty()) {
    return;
  }
  manifest_ = *loaded;
  utcTimingOffsetMs_ = manifest_.utcTimingResolved ? manifest_.utcTimingOffsetMs : 0;
  child_ = createChildSource();
  lastRefreshMs_ = systemNowMs() + utcTimingOffsetMs_;
  prepareChildSource("dash-live", child_);
}

void DashLiveMediaSource::releaseSourceInternal() {
  CompositeMediaSource::releaseSourceInternal();
  childPeriods_.clear();
  child_.reset();
}

void DashLiveMediaSource::onChildSourceInfoRefreshed(const std::string& childSourceId,
    const std::shared_ptr<MediaSource>& mediaSource,
    const std::shared_ptr<Timeline>& newTimeline) {
  static_cast<void>(childSourceId);
  static_cast<void>(mediaSource);
  refreshSourceInfo(newTimeline);
}

bool DashLiveMediaSource::refreshIfNeeded() {
  if (child_ == nullptr || manifestUrl_.empty()) {
    return false;
  }
  auto periodChild = std::dynamic_pointer_cast<DashPeriodMediaSource>(child_);
  auto multiPeriodChild = std::dynamic_pointer_cast<DashMultiPeriodMediaSource>(child_);
  const bool compositeChild = periodChild == nullptr && multiPeriodChild == nullptr;
  const int64_t now = systemNowMs() + utcTimingOffsetMs_;
  if (now < nextRefreshMs_) {
    return false;
  }
  if (!manifest_.needsRefresh(now, lastRefreshMs_)) {
    return false;
  }
  const auto loaded = loader_.load();
  if (!loaded.has_value() ||
      (manifest_.publishTimeMs > 0 && loaded->publishTimeMs == manifest_.publishTimeMs)) {
    lastRefreshMs_ = now;
    ++refreshFailureCount_;
    const int64_t backoffMs = std::min<int64_t>(30'000, 1'000 << std::min<size_t>(5, refreshFailureCount_));
    nextRefreshMs_ = now + backoffMs;
    return false;
  }
  if (loaded->utcTimingResolved) {
    utcTimingOffsetMs_ = loaded->utcTimingOffsetMs;
  }
  bool changed = manifest_.mergeFrom(*loaded);
  manifest_.trimToAvailabilityWindow(systemNowMs() + utcTimingOffsetMs_);
  const auto previousPeriodStarts = periodStarts_;
  auto nextChild = compositeChild ? nullptr : createChildSource();
  if (nextChild != nullptr && periodStarts_ != previousPeriodStarts) {
    if (hasChildSource("dash-live")) {
      releaseChildSource("dash-live");
    }
    childPeriods_.clear();
    child_ = std::move(nextChild);
    prepareChildSource("dash-live", child_);
    changed = true;
  } else if (changed) {
    if (periodChild != nullptr) {
      periodChild->appendManifest(manifest_);
      appendedSegmentCount_ += periodChild->getLastAppendedSegmentCount();
    } else if (multiPeriodChild != nullptr) {
      multiPeriodChild->appendManifest(manifest_);
      appendedSegmentCount_ += multiPeriodChild->getLastAppendedSegmentCount();
    } else if (!livePeriodChildren_.empty()) {
      // The single-period live source is a MergingMediaSource of audio/video periods. Append the
      // new window to each child so the already-created MergingMediaPeriod keeps its streams.
      for (const auto& child : livePeriodChildren_) {
        child->appendManifest(manifest_);
        appendedSegmentCount_ += child->getLastAppendedSegmentCount();
      }
    } else {
      if (hasChildSource("dash-live")) {
        releaseChildSource("dash-live");
      }
      childPeriods_.clear();
      child_ = std::move(nextChild);
      prepareChildSource("dash-live", child_);
    }
    ++refreshCount_;
  }
  lastRefreshMs_ = now;
  refreshFailureCount_ = 0;
  nextRefreshMs_ = 0;
  return changed;
}

std::shared_ptr<MediaPeriod> DashLiveMediaSource::createPeriod(MediaPeriodId id,
    const std::shared_ptr<Allocator>& allocator,
    const int64_t startPositionUs) {
  if (child_ == nullptr) {
    return nullptr;
  }
  refreshIfNeeded();
  auto childPeriod = child_->createPeriod(id, allocator, startPositionUs);
  if (childPeriod == nullptr) {
    return nullptr;
  }
  auto source = std::static_pointer_cast<DashLiveMediaSource>(shared_from_this());
  auto period = std::make_shared<DashLiveMediaPeriod>(source, childPeriod);
  childPeriods_.emplace(period.get(), childPeriod);
  return period;
}

void DashLiveMediaSource::releasePeriod(const std::shared_ptr<MediaPeriod>& mediaPeriod) {
  const auto entry = childPeriods_.find(mediaPeriod.get());
  if (entry == childPeriods_.end()) {
    return;
  }
  child_->releasePeriod(entry->second);
  childPeriods_.erase(entry);
}

} // namespace coral
