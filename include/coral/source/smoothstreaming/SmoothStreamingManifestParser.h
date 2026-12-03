/*
 * Copyright (C) 2026 The Coral Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 */
#ifndef CORAL_PLAYBACK_SOURCE_SMOOTHSTREAMING_MANIFEST_PARSER_H
#define CORAL_PLAYBACK_SOURCE_SMOOTHSTREAMING_MANIFEST_PARSER_H

#include <coral/source/smoothstreaming/SmoothStreamingManifest.h>

#include <string>

namespace coral {

/** Parses an IIS Smooth Streaming client manifest (`/Manifest`). */
class SmoothStreamingManifestParser final {
public:
  /**
   * @param url Absolute URL of the manifest, used to resolve the StreamIndex Url template.
   * @param content The XML manifest text.
   */
  [[nodiscard]] static SmoothStreamingManifest parse(
      const std::string& url, std::string content);

  /** Resolves a relative URL against a base URL. */
  [[nodiscard]] static std::string resolveUrl(const std::string& baseUrl, const std::string& uri);

  SmoothStreamingManifestParser() = delete;
};

} // namespace coral

#endif // CORAL_PLAYBACK_SOURCE_SMOOTHSTREAMING_MANIFEST_PARSER_H
