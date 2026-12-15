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
#include <coral/source/CompositeMediaSource.h>

#include <utility>

namespace coral {

class CompositeMediaSource::ChildCaller final : public MediaSourceCaller {
public:
  ChildCaller(std::weak_ptr<CompositeMediaSource> source, std::string id)
      : source_(std::move(source)), id_(std::move(id)) {}

  void onSourceInfoRefreshed(const std::shared_ptr<MediaSource>& source,
      const std::shared_ptr<Timeline>& timeline) override {
    if (auto parent = source_.lock()) {
      parent->onChildSourceInfoRefreshed(id_, source, timeline);
    }
  }

private:
  std::weak_ptr<CompositeMediaSource> source_;
  std::string id_;
};

void CompositeMediaSource::prepareSourceInternal() {
}

void CompositeMediaSource::enableInternal() {
  for (auto& entry : childSources_) {
    entry.second.source->enable(entry.second.caller);
  }
}

void CompositeMediaSource::disableInternal() {
  for (auto& entry : childSources_) {
    entry.second.source->disable(entry.second.caller);
  }
}

void CompositeMediaSource::releaseSourceInternal() {
  for (auto& entry : childSources_) {
    entry.second.source->releaseSource(entry.second.caller);
  }
  childSources_.clear();
}

void CompositeMediaSource::prepareChildSource(
    const std::string& id, const std::shared_ptr<MediaSource>& mediaSource) {
  if (id.empty() || mediaSource == nullptr || childSources_.contains(id)) {
    return;
  }
  auto self = std::static_pointer_cast<CompositeMediaSource>(shared_from_this());
  auto caller = std::make_shared<ChildCaller>(self, id);
  childSources_.emplace(id, ChildSource{mediaSource, caller});
  mediaSource->prepareSource(caller);
  if (!isEnabled()) {
    mediaSource->disable(caller);
  }
}

void CompositeMediaSource::enableChildSource(const std::string& id) {
  const auto entry = childSources_.find(id);
  if (entry != childSources_.end()) {
    entry->second.source->enable(entry->second.caller);
  }
}

void CompositeMediaSource::disableChildSource(const std::string& id) {
  const auto entry = childSources_.find(id);
  if (entry != childSources_.end()) {
    entry->second.source->disable(entry->second.caller);
  }
}

void CompositeMediaSource::releaseChildSource(const std::string& id) {
  const auto entry = childSources_.find(id);
  if (entry == childSources_.end()) {
    return;
  }
  entry->second.source->releaseSource(entry->second.caller);
  childSources_.erase(entry);
}

bool CompositeMediaSource::hasChildSource(const std::string& id) const {
  return childSources_.contains(id);
}

} // namespace coral
