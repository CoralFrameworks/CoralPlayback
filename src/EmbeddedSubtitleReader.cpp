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

#include <coral/playback/EmbeddedSubtitleReader.h>

#include <coral/datasource/DataSource.h>
#include <coral/extractor/DefaultExtractorInput.h>
#include <coral/extractor/DefaultExtractorsFactory.h>
#include <coral/media/Definitions.h>
#include <coral/media/Format.h>
#include <coral/media/Types.h>
#include <coral/source/DefaultProgressiveMediaExtractor.h>

#include <minilog/log.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <map>
#include <sstream>
#include <utility>

namespace coral {
namespace {

/** One low level sample of a text track: its media time and its document. */
struct TextSample {
  int64_t timeUs = 0;
  std::string text;
};

struct CollectedTrack {
  MediaType type = MediaType::kMediaTypeDefault;
  std::shared_ptr<MediaFormat> format;
  std::vector<TextSample> samples;
};

/** Collects the tracks and the text samples of a container without a sample queue. */
class Collector final : public AVExtractorOutput {
 public:
  std::map<int, CollectedTrack> tracks;
  bool tracksEnded = false;
  bool collectSamples = true;

  std::shared_ptr<AVTrackOutput> track(const int id, const MediaType type,
      AVTrackOutput::SampleConsumer) override {
    tracks[id].type = type;
    return makeOutput(id);
  }

  std::shared_ptr<AVTrackOutput> track(const int id, AVTrackOutput::SampleConsumer) override {
    return makeOutput(id);
  }

  void seekMap(std::shared_ptr<AVSeekMap>) override {}

  void endTracks() override {
    tracksEnded = true;
  }

  size_t sampleCount() const {
    size_t count = 0;
    for (const auto& [id, track]: tracks) {
      count += track.samples.size();
    }
    return count;
  }

 private:
  struct Sink final : AVTrackOutput::Consumer {
    Collector* owner;
    int id;

    Sink(Collector* owner, const int id) : owner(owner), id(id) {}

    void consume(const AVSample& sample) override {
      if (!owner->collectSamples || sample.data == nullptr) {
        return;
      }
      auto found = owner->tracks.find(id);
      if (found == owner->tracks.end() || found->second.type != MediaType::kMediaTypeSubtitle) {
        return;
      }
      const auto* data = sample.data->array();
      const auto size = static_cast<size_t>(sample.data->limit());
      if (data == nullptr || size == 0) {
        return;
      }
      found->second.samples.push_back(TextSample{ sample.timeUs, std::string(
        reinterpret_cast<const char*>(data), size) });
    }

    void setFormat(const std::shared_ptr<MediaFormat>& format) override {
      auto found = owner->tracks.find(id);
      if (found != owner->tracks.end()) {
        found->second.format = format;
      }
    }
  };

  std::shared_ptr<AVTrackOutput> makeOutput(const int id) {
    auto sink = std::make_shared<Sink>(this, id);
    sinks.push_back(sink);
    return std::make_shared<AVTrackOutput>(id, sink);
  }

  std::vector<std::shared_ptr<Sink>> sinks;
};

/** Demuxes @p path; @p collectSamples false stops once the tracks are known. */
bool demux(const std::string& path, Collector* collector) {
  auto source = std::make_shared<AVFileDataSource>();
  if (source == nullptr || !source->open(path)) {
    MINILOG_WARN("embedded subtitles: cannot open {}", path);
    return false;
  }
  AVDefaultExtractorInput input(source, 0);
  auto extractor = std::make_unique<DefaultProgressiveMediaExtractor>(
    AVExtractorsFactory::createDefault(FileTypes::inferFileTypeFromUrl(path)));
  extractor->init(*collector);
  if (extractor->sniff(input) <= AVExtractorsFactory::kSniffResultNone) {
    MINILOG_WARN("embedded subtitles: no extractor recognized {}", path);
    return false;
  }
  int64_t iterations = 0;
  while (iterations++ < 2000000) {
    const auto positionBefore = input.getPosition();
    const auto samplesBefore = collector->sampleCount();
    const auto result = extractor->read(input);
    if (result == AVExtractor::kResultEndOfInput) {
      break;
    }
    if (!collector->collectSamples && collector->tracksEnded) {
      break;
    }
    if (input.getPosition() == positionBefore && collector->sampleCount() == samplesBefore) {
      break;
    }
  }
  return true;
}

std::string trim(std::string value) {
  const auto notSpace = [](const unsigned char character) { return std::isspace(character) == 0; };
  value.erase(value.begin(), std::find_if(value.begin(), value.end(), notSpace));
  value.erase(std::find_if(value.rbegin(), value.rend(), notSpace).base(), value.end());
  return value;
}

/** Removes ASS override blocks and normalises the line breaks of a cue. */
std::string cleanText(const std::string& text) {
  std::string clean;
  bool inBraces = false;
  for (size_t index = 0; index < text.size(); ++index) {
    const char character = text[index];
    if (character == '{') {
      inBraces = true;
      continue;
    }
    if (character == '}') {
      inBraces = false;
      continue;
    }
    if (inBraces) {
      continue;
    }
    if (character == '\\' && index + 1 < text.size() &&
        (text[index + 1] == 'N' || text[index + 1] == 'n')) {
      clean.push_back('\n');
      ++index;
      continue;
    }
    clean.push_back(character);
  }
  return trim(clean);
}

/** Parses `HH:MM:SS,mmm` (SubRip), `HH:MM:SS.mmm` (WebVTT) or `H:MM:SS.cc` (SSA). */
int64_t parseTimecode(const std::string& value) {
  int hours = 0;
  int minutes = 0;
  int seconds = 0;
  int fraction = 0;
  char separator = '\0';
  if (std::sscanf(value.c_str(), "%d:%d:%d%c%d", &hours, &minutes, &seconds, &separator, &fraction) <
      4) {
    return -1;
  }
  int64_t fractionUs = 0;
  if (separator == ',' || separator == '.') {
    // Two digits are centiseconds (SSA), three are milliseconds (SubRip/WebVTT).
    std::string digits = value.substr(value.find(separator) + 1);
    digits.erase(std::remove_if(digits.begin(), digits.end(),
      [](const unsigned char character) { return std::isdigit(character) == 0; }), digits.end());
    if (digits.size() == 2) {
      fractionUs = std::stoll(digits) * 10000;
    } else if (!digits.empty()) {
      fractionUs = std::stoll(digits.substr(0, std::min<size_t>(digits.size(), 3))) *
                   static_cast<int64_t>(std::pow(10, 3 - std::min<size_t>(digits.size(), 3)));
    }
  }
  return (static_cast<int64_t>(hours) * 3600 + minutes * 60 + seconds) * 1000000 + fractionUs;
}

/** Parses a SubRip or WebVTT sample, whose start times are relative to the sample time. */
void parseSubRipDocument(const std::string& document, const int64_t baseUs,
    std::vector<EmbeddedSubtitleCue>* cues) {
  std::istringstream stream(document);
  std::string line;
  std::vector<std::string> lines;
  while (std::getline(stream, line)) {
    lines.push_back(line);
  }
  size_t index = 0;
  while (index < lines.size()) {
    std::string current = trim(lines[index]);
    ++index;
    if (current.empty() || current == "WEBVTT") {
      continue;
    }
    // A numeric cue id is optional; the time line is the one that carries "-->".
    if (current.find("-->") == std::string::npos && index < lines.size() &&
        lines[index].find("-->") != std::string::npos) {
      current = trim(lines[index]);
      ++index;
    }
    const auto arrow = current.find("-->");
    if (arrow == std::string::npos) {
      continue;
    }
    const std::string startText = trim(current.substr(0, arrow));
    const std::string endText = trim(current.substr(arrow + 3));
    const int64_t startUs = parseTimecode(startText);
    const int64_t endUs = parseTimecode(endText);
    std::string text;
    while (index < lines.size() && !trim(lines[index]).empty()) {
      if (!text.empty()) text.push_back('\n');
      text += lines[index];
      ++index;
    }
    if (startUs < 0 || endUs <= startUs) {
      continue;
    }
    const std::string cleaned = cleanText(text);
    if (cleaned.empty()) {
      continue;
    }
    cues->push_back(EmbeddedSubtitleCue{ baseUs + startUs, baseUs + endUs, cleaned });
  }
}

/** Parses an ASS/SSA `Dialogue:` sample, whose start times are relative to the sample time. */
void parseAssDocument(const std::string& document, const int64_t baseUs,
    std::vector<EmbeddedSubtitleCue>* cues) {
  const auto dialogue = document.find("Dialogue:");
  if (dialogue == std::string::npos) {
    return;
  }
  const std::string rest = document.substr(dialogue + 9);
  // layer,start,end,style,name,marginL,marginR,marginV,effect,text
  std::vector<std::string> fields;
  size_t position = 0;
  for (int field = 0; field < 9; ++field) {
    const size_t comma = rest.find(',', position);
    if (comma == std::string::npos) {
      return;
    }
    fields.push_back(rest.substr(position, comma - position));
    position = comma + 1;
  }
  if (fields.size() < 9) {
    return;
  }
  const int64_t startUs = parseTimecode(trim(fields[1]));
  const int64_t endUs = parseTimecode(trim(fields[2]));
  const std::string text = cleanText(rest.substr(position));
  if (startUs < 0 || endUs <= startUs || text.empty()) {
    return;
  }
  cues->push_back(EmbeddedSubtitleCue{ baseUs + startUs, baseUs + endUs, text });
}

std::string mimeOf(const std::shared_ptr<MediaFormat>& format) {
  return format != nullptr ? format->getMimeType() : std::string();
}

std::vector<EmbeddedSubtitleCue> parseTrack(const CollectedTrack& track) {
  std::vector<EmbeddedSubtitleCue> cues;
  const std::string mime = mimeOf(track.format);
  const bool ass = mime.find("ssa") != std::string::npos || mime.find("ass") != std::string::npos;
  const bool vtt = mime.find("vtt") != std::string::npos;
  for (const TextSample& sample: track.samples) {
    const int64_t baseUs = sample.timeUs == Definitions::kTimeUnset ? 0 : sample.timeUs;
    const auto first = sample.text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
      continue;
    }
    const std::string body = sample.text.substr(first);
    const bool looksAss = body.rfind("Dialogue:", 0) == 0;
    const bool looksVtt = body.rfind("WEBVTT", 0) == 0;
    if (ass || looksAss) {
      parseAssDocument(body, baseUs, &cues);
    } else if (vtt || looksVtt || body.find("-->") != std::string::npos) {
      parseSubRipDocument(body, baseUs, &cues);
    } else {
      MINILOG_WARN("embedded subtitles: unsupported text sample of mime '{}'", mime);
    }
  }
  std::sort(cues.begin(), cues.end(),
    [](const EmbeddedSubtitleCue& left, const EmbeddedSubtitleCue& right) {
      return left.startUs < right.startUs;
    });
  return cues;
}

std::vector<EmbeddedSubtitleTrack> textTracks(const Collector& collector) {
  std::vector<EmbeddedSubtitleTrack> tracks;
  for (const auto& [id, track]: collector.tracks) {
    if (track.type != MediaType::kMediaTypeSubtitle) {
      continue;
    }
    EmbeddedSubtitleTrack info;
    info.id = id;
    info.mimeType = mimeOf(track.format);
    if (track.format != nullptr) {
      info.language = track.format->getLanguage();
      info.label = track.format->getLabel();
    }
    tracks.push_back(std::move(info));
  }
  return tracks;
}

} // namespace anonymous

std::vector<EmbeddedSubtitleTrack> EmbeddedSubtitleReader::listTracks(const std::string& path) {
  Collector collector;
  collector.collectSamples = false;
  if (!demux(path, &collector)) {
    return {};
  }
  return textTracks(collector);
}

std::vector<EmbeddedSubtitleCue> EmbeddedSubtitleReader::read(const std::string& path,
    const int trackId) {
  Collector collector;
  if (!demux(path, &collector)) {
    return {};
  }
  const auto found = collector.tracks.find(trackId);
  if (found == collector.tracks.end() ||
      found->second.type != MediaType::kMediaTypeSubtitle) {
    MINILOG_WARN("embedded subtitles: track {} is not a text track of {}", trackId, path);
    return {};
  }
  return parseTrack(found->second);
}

std::vector<EmbeddedSubtitleCue> EmbeddedSubtitleReader::readOrdinal(const std::string& path,
    const int ordinal) {
  const auto tracks = listTracks(path);
  if (ordinal < 0 || static_cast<size_t>(ordinal) >= tracks.size()) {
    return {};
  }
  return read(path, tracks[static_cast<size_t>(ordinal)].id);
}

} // namespace coral
