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
#ifndef CORAL_PLAYBACK_SOURCE_DASH_EMSG_SCANNING_DATA_SOURCE_H
#define CORAL_PLAYBACK_SOURCE_DASH_EMSG_SCANNING_DATA_SOURCE_H

#include <coral/source/dash/EmsgBoxScanner.h>
#include <coral/source/dash/PlayerEmsgHandler.h>

#include <coral/datasource/DataSource.h>

#include <memory>
#include <string>
#include <utility>

namespace coral {

/** A data source wrapper that forwards every completed `emsg` box to a handler. */
class EmsgScanningDataSource final : public AVDataSource {
public:
  EmsgScanningDataSource(AVDataSourceFactory factory,
      std::shared_ptr<PlayerEmsgHandler> handler)
      : factory_(std::move(factory)), handler_(std::move(handler)) {
  }

  bool open(const std::string& uri) override {
    uri_ = uri;
    scanner_.reset();
    delegate_ = factory_ != nullptr ? factory_(uri) : nullptr;
    return delegate_ != nullptr && delegate_->open(uri);
  }

  int readAt(const long position, uint8_t* buffer, const size_t offset,
      const size_t length) override {
    if (delegate_ == nullptr) {
      return 0;
    }
    const int read = delegate_->readAt(position, buffer, offset, length);
    if (read > 0 && handler_ != nullptr) {
      for (const auto& event : scanner_.feed(buffer + offset, static_cast<size_t>(read))) {
        handler_->onEvent(event);
      }
    }
    return read;
  }

  [[nodiscard]] long getLength() const override {
    return delegate_ != nullptr ? delegate_->getLength() : -1;
  }
  [[nodiscard]] const std::string& getUri() const override { return uri_; }
  void close() override {
    if (delegate_ != nullptr) {
      delegate_->close();
    }
  }
  [[nodiscard]] bool isOpen() const override {
    return delegate_ != nullptr && delegate_->isOpen();
  }

private:
  AVDataSourceFactory factory_;
  std::shared_ptr<PlayerEmsgHandler> handler_;
  std::shared_ptr<AVDataSource> delegate_;
  EmsgBoxScanner scanner_;
  std::string uri_;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_DASH_EMSG_SCANNING_DATA_SOURCE_H
