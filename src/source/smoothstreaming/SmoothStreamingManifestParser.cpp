/*
 * Copyright (C) 2026 The Coral Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 */
#include <coral/source/smoothstreaming/SmoothStreamingManifestParser.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <cstdlib>
#include <sstream>
#include <unordered_map>
#include <utility>

namespace coral {
namespace {

std::string trim(const std::string& value) {
  size_t begin = 0;
  while (begin < value.size() && std::isspace(static_cast<unsigned char>(value[begin])) != 0) {
    ++begin;
  }
  size_t end = value.size();
  while (end > begin && std::isspace(static_cast<unsigned char>(value[end - 1])) != 0) {
    --end;
  }
  return value.substr(begin, end - begin);
}

std::unordered_map<std::string, std::string> parseAttributes(const std::string& text) {
  std::unordered_map<std::string, std::string> attributes;
  size_t offset = 0;
  while (offset < text.size()) {
    const size_t equals = text.find('=', offset);
    if (equals == std::string::npos) {
      break;
    }
    const std::string key = trim(text.substr(offset, equals - offset));
    const size_t quote = text.find('"', equals + 1);
    if (quote == std::string::npos) {
      break;
    }
    const size_t close = text.find('"', quote + 1);
    if (close == std::string::npos) {
      break;
    }
    if (!key.empty()) {
      attributes[key] = text.substr(quote + 1, close - quote - 1);
    }
    offset = close + 1;
  }
  return attributes;
}

std::string attribute(const std::unordered_map<std::string, std::string>& attributes,
    const char* key) {
  const auto found = attributes.find(key);
  return found == attributes.end() ? std::string() : found->second;
}

int64_t parseInt64(const std::string& value, const int64_t fallback = 0) {
  if (value.empty()) {
    return fallback;
  }
  return std::strtoll(value.c_str(), nullptr, 10);
}

int parseInt(const std::string& value, const int fallback = 0) {
  return static_cast<int>(parseInt64(value, fallback));
}

bool parseBool(const std::string& value, const bool fallback = false) {
  if (value.empty()) {
    return fallback;
  }
  return value == "TRUE" || value == "true" || value == "True" || value == "1";
}

std::vector<uint8_t> decodeHex(const std::string& text) {
  std::vector<uint8_t> bytes;
  if (text.size() % 2 != 0) {
    return bytes;
  }
  auto nibble = [](const char c) -> int {
    if (c >= '0' && c <= '9') {
      return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
      return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
      return c - 'A' + 10;
    }
    return -1;
  };
  bytes.reserve(text.size() / 2);
  for (size_t i = 0; i < text.size(); i += 2) {
    const int high = nibble(text[i]);
    const int low = nibble(text[i + 1]);
    if (high < 0 || low < 0) {
      bytes.clear();
      return bytes;
    }
    bytes.push_back(static_cast<uint8_t>((high << 4) | low));
  }
  return bytes;
}

std::vector<uint8_t> decodeBase64(const std::string& text) {
  static const char table[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::vector<uint8_t> result;
  int value = 0;
  int bits = -8;
  for (const char c : text) {
    if (c == '=') {
      break;
    }
    const char* found = std::strchr(table, c);
    if (found == nullptr) {
      continue;
    }
    value = (value << 6) + static_cast<int>(found - table);
    bits += 6;
    if (bits >= 0) {
      result.push_back(static_cast<uint8_t>((value >> bits) & 0xFF));
      bits -= 8;
    }
  }
  return result;
}

std::string tagAttributes(const std::string& content, const size_t start) {
  const size_t end = content.find('>', start);
  if (end == std::string::npos) {
    return {};
  }
  const size_t nameEnd = content.find_first_of(" \t\r\n", start);
  if (nameEnd == std::string::npos || nameEnd > end) {
    return {};
  }
  return content.substr(nameEnd, end - nameEnd);
}

} // namespace

int64_t SmoothStreamIndex::getChunkStartUs(const size_t index) const {
  if (index >= fragments.size() || timescale <= 0) {
    return 0;
  }
  return fragments[index].startTicks * 1'000'000 / timescale;
}

int64_t SmoothStreamIndex::getChunkDurationUs(const size_t index) const {
  if (index >= fragments.size() || timescale <= 0) {
    return 0;
  }
  return fragments[index].durationTicks * 1'000'000 / timescale;
}

std::string SmoothStreamIndex::buildRequestUri(const size_t qualityIndex,
    const size_t chunkIndex) const {
  if (qualityIndex >= qualities.size() || chunkIndex >= fragments.size()) {
    return {};
  }
  std::string uri = urlTemplate;
  const std::string bitrate = std::to_string(qualities[qualityIndex].bitrate);
  const std::string start = std::to_string(fragments[chunkIndex].startTicks);
  const auto replaceAll = [&uri](const std::string& from, const std::string& to) {
    size_t position = 0;
    while ((position = uri.find(from, position)) != std::string::npos) {
      uri.replace(position, from.size(), to);
      position += to.size();
    }
  };
  replaceAll("{bitrate}", bitrate);
  replaceAll("{Bitrate}", bitrate);
  replaceAll("{start time}", start);
  replaceAll("{start_time}", start);
  return uri;
}

std::string SmoothStreamingManifestParser::resolveUrl(const std::string& baseUrl,
    const std::string& uri) {
  if (uri.empty()) {
    return baseUrl;
  }
  if (uri.rfind("http://", 0) == 0 || uri.rfind("https://", 0) == 0 ||
      uri.rfind("file://", 0) == 0) {
    return uri;
  }
  if (uri.rfind("//", 0) == 0) {
    const size_t scheme = baseUrl.find("://");
    return scheme == std::string::npos ? uri : baseUrl.substr(0, scheme + 1) + uri;
  }
  const size_t slash = baseUrl.find_last_of("/\\");
  return slash == std::string::npos ? uri : baseUrl.substr(0, slash + 1) + uri;
}

SmoothStreamingManifest SmoothStreamingManifestParser::parse(const std::string& url,
    std::string content) {
  if (content.size() >= 2 && static_cast<unsigned char>(content[0]) == 0xFF &&
      static_cast<unsigned char>(content[1]) == 0xFE) {
    std::string utf8;
    utf8.reserve(content.size() / 2);
    for (size_t i = 2; i + 1 < content.size(); i += 2) {
      const uint16_t code = static_cast<uint16_t>(
          static_cast<unsigned char>(content[i]) |
          (static_cast<unsigned char>(content[i + 1]) << 8));
      utf8.push_back(code < 0x80 ? static_cast<char>(code) : '?');
    }
    content = std::move(utf8);
  }
  SmoothStreamingManifest manifest;
  const size_t mediaStart = content.find("<SmoothStreamingMedia");
  if (mediaStart == std::string::npos) {
    return manifest;
  }
  const auto mediaAttributes = parseAttributes(tagAttributes(content, mediaStart));
  manifest.majorVersion = parseInt(attribute(mediaAttributes, "MajorVersion"));
  manifest.minorVersion = parseInt(attribute(mediaAttributes, "MinorVersion"));
  manifest.timescale = parseInt64(attribute(mediaAttributes, "TimeScale"), 10'000'000);
  manifest.durationTicks = parseInt64(attribute(mediaAttributes, "Duration"));
  manifest.dvrWindowTicks = parseInt64(attribute(mediaAttributes, "DVRWindowLength"));
  manifest.isLive = parseBool(attribute(mediaAttributes, "IsLive"));
  const std::string lookAhead = attribute(mediaAttributes, "LookaheadCount");
  manifest.lookAheadCount = lookAhead.empty() ? -1 : parseInt(lookAhead);

  size_t protection = content.find("<ProtectionHeader");
  if (protection != std::string::npos) {
    const auto protectionAttributes = parseAttributes(tagAttributes(content, protection));
    manifest.protectionSystemId = attribute(protectionAttributes, "SystemID");
    const size_t bodyStart = content.find('>', protection);
    const size_t bodyEnd = content.find("</ProtectionHeader>", bodyStart);
    if (bodyStart != std::string::npos && bodyEnd != std::string::npos) {
      manifest.protectionData =
          decodeBase64(trim(content.substr(bodyStart + 1, bodyEnd - bodyStart - 1)));
    }
  }

  size_t streamStart = 0;
  while ((streamStart = content.find("<StreamIndex", streamStart)) != std::string::npos) {
    const size_t streamEnd = content.find("</StreamIndex>", streamStart);
    if (streamEnd == std::string::npos) {
      break;
    }
    const auto streamAttributes = parseAttributes(tagAttributes(content, streamStart));
    SmoothStreamIndex stream;
    stream.type = attribute(streamAttributes, "Type");
    stream.subType = attribute(streamAttributes, "Subtype");
    stream.name = attribute(streamAttributes, "Name");
    stream.language = attribute(streamAttributes, "Language");
    stream.urlTemplate =
        resolveUrl(url, attribute(streamAttributes, "Url"));
    stream.timescale = parseInt64(attribute(streamAttributes, "TimeScale"), manifest.timescale);
    stream.chunkCount = parseInt(attribute(streamAttributes, "Chunks"));
    stream.maxWidth = parseInt(attribute(streamAttributes, "MaxWidth"));
    stream.maxHeight = parseInt(attribute(streamAttributes, "MaxHeight"));
    stream.displayWidth = parseInt(attribute(streamAttributes, "DisplayWidth"));
    stream.displayHeight = parseInt(attribute(streamAttributes, "DisplayHeight"));

    size_t qualityStart = streamStart;
    while ((qualityStart = content.find("<QualityLevel", qualityStart)) != std::string::npos &&
           qualityStart < streamEnd) {
      const auto qualityAttributes = parseAttributes(tagAttributes(content, qualityStart));
      SmoothStreamQuality quality;
      quality.index = parseInt(attribute(qualityAttributes, "Index"));
      quality.bitrate = parseInt(attribute(qualityAttributes, "Bitrate"));
      quality.fourCC = attribute(qualityAttributes, "FourCC");
      quality.width = parseInt(attribute(qualityAttributes, "MaxWidth"));
      quality.height = parseInt(attribute(qualityAttributes, "MaxHeight"));
      quality.samplingRate = parseInt(attribute(qualityAttributes, "SamplingRate"));
      quality.channels = parseInt(attribute(qualityAttributes, "Channels"));
      quality.audioTag = parseInt(attribute(qualityAttributes, "AudioTag"));
      quality.packetSize = parseInt(attribute(qualityAttributes, "PacketSize"));
      quality.language = attribute(qualityAttributes, "Language");
      quality.codecPrivateData = decodeHex(attribute(qualityAttributes, "CodecPrivateData"));
      stream.qualities.push_back(std::move(quality));
      qualityStart += 13;
    }

    int64_t nextStart = 0;
    size_t fragmentStart = streamStart;
    while ((fragmentStart = content.find("<c ", fragmentStart)) != std::string::npos &&
           fragmentStart < streamEnd) {
      const auto fragmentAttributes = parseAttributes(tagAttributes(content, fragmentStart));
      SmoothStreamFragment fragment;
      const std::string start = attribute(fragmentAttributes, "t");
      fragment.startTicks = start.empty() ? nextStart : parseInt64(start);
      fragment.durationTicks = parseInt64(attribute(fragmentAttributes, "d"));
      nextStart = fragment.startTicks + fragment.durationTicks;
      stream.fragments.push_back(fragment);
      fragmentStart += 3;
    }
    if (stream.chunkCount == 0) {
      stream.chunkCount = static_cast<int>(stream.fragments.size());
    }
    manifest.streams.push_back(std::move(stream));
    streamStart = streamEnd + 14;
  }
  return manifest;
}

} // namespace coral
