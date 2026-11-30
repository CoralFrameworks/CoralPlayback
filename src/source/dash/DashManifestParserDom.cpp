#include <coral/source/dash/DashManifest.h>

#include <coral/source/xml/Xml.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>
#include <unordered_map>
#include <vector>

namespace coral {
namespace {

std::string localName(const std::string& name) {
  const size_t colon = name.find(':');
  return colon == std::string::npos ? name : name.substr(colon + 1);
}

std::string trim(const std::string& value) {
  size_t begin = 0;
  size_t end = value.size();
  while (begin < end && std::isspace(static_cast<unsigned char>(value[begin])) != 0) {
    ++begin;
  }
  while (end > begin && std::isspace(static_cast<unsigned char>(value[end - 1])) != 0) {
    --end;
  }
  return value.substr(begin, end - begin);
}

std::string attribute(const XmlNode& node, const std::string& name) {
  for (const auto& attribute : node.attributes) {
    if (attribute.first == name) {
      return attribute.second;
    }
  }
  return {};
}

std::string attributeLocal(const XmlNode& node, const std::string& name) {
  for (const auto& attribute : node.attributes) {
    if (localName(attribute.first) == name) {
      return attribute.second;
    }
  }
  return {};
}

const XmlNode* child(const XmlNode& node, const std::string& name) {
  for (const auto& candidate : node.children) {
    if (localName(candidate.name) == name) {
      return &candidate;
    }
  }
  return nullptr;
}

std::vector<const XmlNode*> children(const XmlNode& node, const std::string& name) {
  std::vector<const XmlNode*> result;
  for (const auto& candidate : node.children) {
    if (localName(candidate.name) == name) {
      result.push_back(&candidate);
    }
  }
  return result;
}

int64_t parseInt64(const std::string& value, const int64_t fallback = 0) {
  return value.empty() ? fallback : std::strtoll(value.c_str(), nullptr, 10);
}

int parseInt(const std::string& value, const int fallback = 0) {
  return static_cast<int>(parseInt64(value, fallback));
}

int64_t parseDurationUs(const std::string& value) {
  if (value.empty() || value[0] != 'P') {
    return 0;
  }
  int64_t total = 0;
  size_t offset = 1;
  double number = 0;
  bool inTime = false;
  while (offset < value.size()) {
    if (value[offset] == 'T') {
      inTime = true;
      ++offset;
      continue;
    }
    if (std::isdigit(static_cast<unsigned char>(value[offset])) != 0) {
      char* end = nullptr;
      number = std::strtod(value.c_str() + offset, &end);
      offset = static_cast<size_t>(end - value.c_str());
      continue;
    }
    switch (value[offset]) {
      case 'D': total += static_cast<int64_t>(number * 86400.0 * 1'000'000.0); break;
      case 'H': total += static_cast<int64_t>(number * 3600.0 * 1'000'000.0); break;
      case 'M': total += static_cast<int64_t>(number * (inTime ? 60.0 : 60.0) * 1'000'000.0); break;
      case 'S': total += static_cast<int64_t>(number * 1'000'000.0); break;
      default: break;
    }
    number = 0;
    ++offset;
  }
  return total;
}

std::vector<uint8_t> decodeBase64(const std::string& text) {
  std::vector<uint8_t> result;
  int accumulation = 0;
  int bits = 0;
  for (const char ch : text) {
    int value = -1;
    if (ch >= 'A' && ch <= 'Z') value = ch - 'A';
    else if (ch >= 'a' && ch <= 'z') value = ch - 'a' + 26;
    else if (ch >= '0' && ch <= '9') value = ch - '0' + 52;
    else if (ch == '+') value = 62;
    else if (ch == '/') value = 63;
    if (value < 0) continue;
    accumulation = (accumulation << 6) | value;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      result.push_back(static_cast<uint8_t>((accumulation >> bits) & 0xFF));
    }
  }
  return result;
}

std::vector<uint8_t> parseKid(const std::string& value) {
  std::vector<uint8_t> digits;
  for (const char ch : value) {
    if (ch == '-') {
      continue;
    }
    if (ch == '0' && digits.empty()) {
      // Keep leading zeroes of a normal hex KID; this branch only documents intent.
    }
    if (std::isxdigit(static_cast<unsigned char>(ch)) == 0) {
      continue;
    }
    const int digit = ch >= '0' && ch <= '9'
        ? ch - '0'
        : (ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : ch - 'A' + 10);
    digits.push_back(static_cast<uint8_t>(digit));
  }
  std::vector<uint8_t> result;
  for (size_t i = 0; i + 1 < digits.size(); i += 2) {
    result.push_back(static_cast<uint8_t>((digits[i] << 4) | digits[i + 1]));
  }
  return result;
}

std::string substitute(const std::string& value, const DashRepresentation& representation,
    const int64_t number, const int64_t time) {
  std::string result = value;
  // Protect the escaped dollar before replacing the template variables.
  size_t escaped = 0;
  while ((escaped = result.find("$$", escaped)) != std::string::npos) {
    result.replace(escaped, 2, "\x01");
    ++escaped;
  }
  size_t pos = 0;
  while ((pos = result.find("$RepresentationID$", pos)) != std::string::npos) {
    result.replace(pos, std::string("$RepresentationID$").size(), representation.id);
    pos += representation.id.size();
  }
  pos = 0;
  while ((pos = result.find("$Bandwidth$", pos)) != std::string::npos) {
    const std::string bandwidth = std::to_string(representation.bandwidth);
    result.replace(pos, std::string("$Bandwidth$").size(), bandwidth);
    pos += bandwidth.size();
  }
  pos = 0;
  while ((pos = result.find("$Number", pos)) != std::string::npos) {
    const size_t percent = result.find('%', pos);
    const size_t dollar = result.find('$', pos + 1);
    if (dollar == std::string::npos) break;
    std::string replacement = std::to_string(number);
    if (percent != std::string::npos && percent < dollar) {
      const int width = std::atoi(result.c_str() + percent + 2);
      char buffer[64] = {};
      std::snprintf(buffer, sizeof(buffer), "%0*lld", width, static_cast<long long>(number));
      replacement = buffer;
    }
    result.replace(pos, dollar - pos + 1, replacement);
    pos += replacement.size();
  }
  pos = 0;
  while ((pos = result.find("$Time", pos)) != std::string::npos) {
    const size_t percent = result.find('%', pos);
    const size_t dollar = result.find('$', pos + 1);
    if (dollar == std::string::npos) break;
    std::string replacement = std::to_string(time);
    if (percent != std::string::npos && percent < dollar) {
      const int width = std::atoi(result.c_str() + percent + 2);
      char buffer[64] = {};
      std::snprintf(buffer, sizeof(buffer), "%0*lld", width, static_cast<long long>(time));
      replacement = buffer;
    }
    result.replace(pos, dollar - pos + 1, replacement);
    pos += replacement.size();
  }
  escaped = 0;
  while ((escaped = result.find('\x01', escaped)) != std::string::npos) {
    result.replace(escaped, 1, "$");
    ++escaped;
  }
  return result;
}

std::vector<std::string> nodeBases(const XmlNode& node, const std::string& parentBase) {
  std::vector<std::string> bases;
  for (const XmlNode* base : children(node, "BaseURL")) {
    if (base != nullptr && !trim(base->text).empty()) {
      bases.push_back(DashManifestParser::resolveUrl(parentBase, trim(base->text)));
    }
  }
  if (bases.empty()) {
    bases.push_back(parentBase);
  }
  return bases;
}

std::string nodeBase(const XmlNode& node, const std::string& parentBase) {
  return nodeBases(node, parentBase).front();
}

void appendContentProtection(const XmlNode& node, DashRepresentation& representation) {
  for (const XmlNode* protection : children(node, "ContentProtection")) {
    DrmSchemeInitData scheme;
    scheme.type = attribute(*protection, "schemeIdUri");
    const std::string value = attribute(*protection, "value");
    scheme.data.assign(value.begin(), value.end());
    const std::string kid = attribute(*protection, "cenc:default_KID");
    if (!kid.empty()) {
      scheme.keyId = parseKid(kid);
    }
    if (const XmlNode* pssh = child(*protection, "pssh"); pssh != nullptr) {
      const auto data = decodeBase64(trim(pssh->text));
      if (!data.empty()) {
        scheme.data = data;
      }
    } else if (const XmlNode* pro = child(*protection, "pro"); pro != nullptr &&
        scheme.data.size() <= 3) {
      const auto data = decodeBase64(trim(pro->text));
      if (!data.empty()) {
        scheme.data = data;
      }
    }
    representation.drmInitData.add(std::move(scheme));
  }
}

void buildTimeline(const XmlNode* timeline, DashRepresentation& representation,
    const DashManifest& manifest) {
  if (timeline == nullptr) return;
  const int64_t periodTicks = representation.periodDurationUs > 0 &&
          representation.timescale > 0
      ? representation.periodDurationUs * representation.timescale / 1'000'000
      : (manifest.durationUs > 0 && representation.timescale > 0
            ? manifest.durationUs * representation.timescale / 1'000'000
            : 0);
  int64_t segmentTime = 0;
  for (const XmlNode* entry : children(*timeline, "S")) {
    const int64_t repeat = parseInt64(attribute(*entry, "r"), 0);
    const int64_t duration = parseInt64(attribute(*entry, "d"), 0);
    const std::string t = attribute(*entry, "t");
    if (!t.empty()) segmentTime = parseInt64(t, 0);
    int64_t repeats = repeat >= 0 ? repeat + 1 : 1;
    if (repeat < 0 && duration > 0 && periodTicks > segmentTime) {
      repeats = std::max<int64_t>(1, (periodTicks - segmentTime) / duration);
    }
    for (int64_t i = 0; i < repeats; ++i) {
      const int64_t ptoTicks = representation.presentationTimeOffsetUs *
          representation.timescale / 1'000'000;
      representation.segmentTimes.push_back(segmentTime);
      representation.segmentTimesUs.push_back(
          std::max<int64_t>(0, (segmentTime - ptoTicks) * 1'000'000 /
              representation.timescale));
      representation.segmentDurationsUs.push_back(
          duration * 1'000'000 / representation.timescale);
      segmentTime += duration;
    }
  }
}

void applyAvailability(const XmlNode* node, DashRepresentation& representation) {
  if (node == nullptr) return;
  const std::string offset = attribute(*node, "availabilityTimeOffset");
  if (!offset.empty()) {
    char* end = nullptr;
    const double seconds = std::strtod(offset.c_str(), &end);
    if (end != offset.c_str()) {
      representation.availabilityTimeOffsetUs =
          static_cast<int64_t>(seconds * 1'000'000.0);
    }
  }
  const std::string complete = attribute(*node, "availabilityTimeComplete");
  if (!complete.empty()) {
    representation.availabilityTimeComplete = complete != "false" && complete != "FALSE";
  }
}

void buildSegmentTemplate(const XmlNode* segmentTemplate, DashRepresentation& representation,
    const XmlNode* timeline, const DashManifest& manifest) {
  if (segmentTemplate == nullptr) return;
  applyAvailability(segmentTemplate, representation);
  representation.initializationTemplate = attribute(*segmentTemplate, "initialization");
  representation.mediaTemplate = attribute(*segmentTemplate, "media");
  representation.startNumber = parseInt64(attribute(*segmentTemplate, "startNumber"), 1);
  representation.timescale = parseInt64(attribute(*segmentTemplate, "timescale"), 1);
  representation.segmentDuration = parseInt64(attribute(*segmentTemplate, "duration"), 0);
  const int64_t pto = parseInt64(attribute(*segmentTemplate, "presentationTimeOffset"), 0);
  if (pto > 0 && representation.timescale > 0) {
    representation.presentationTimeOffsetUs = pto * 1'000'000 / representation.timescale;
  }
  if (!representation.initializationTemplate.empty()) {
    representation.initializationUrl = DashManifestParser::resolveUrl(representation.baseUrl,
        substitute(representation.initializationTemplate, representation, 0, 0));
  }
  buildTimeline(timeline, representation, manifest);
  if (representation.mediaTemplate.empty() || representation.timescale <= 0) return;
  if (!representation.segmentTimesUs.empty()) {
    representation.segmentCount = static_cast<int64_t>(representation.segmentTimesUs.size());
    for (int64_t index = 0; index < representation.segmentCount; ++index) {
      const int64_t time = representation.segmentTimes[static_cast<size_t>(index)];
      representation.segmentUrls.push_back(DashManifestParser::resolveUrl(representation.baseUrl,
          substitute(representation.mediaTemplate, representation,
              representation.startNumber + index, time)));
      representation.segmentStartTimesUs.push_back(
          representation.segmentTimesUs[static_cast<size_t>(index)]);
    }
    return;
  }
  if (representation.segmentDuration <= 0) return;
  if (manifest.durationUs > 0 || manifest.dynamic) {
    if (manifest.durationUs > 0) {
      const int64_t segmentDurationUs =
          representation.segmentDuration * 1'000'000 / representation.timescale;
      representation.segmentCount =
          (manifest.durationUs + segmentDurationUs - 1) / segmentDurationUs;
      for (int64_t index = 0; index < representation.segmentCount; ++index) {
        const int64_t time = index * representation.segmentDuration;
        representation.segmentUrls.push_back(DashManifestParser::resolveUrl(representation.baseUrl,
            substitute(representation.mediaTemplate, representation,
                representation.startNumber + index, time)));
        representation.segmentStartTimesUs.push_back(time * 1'000'000 /
            representation.timescale);
        representation.segmentDurationsUs.push_back(segmentDurationUs);
      }
    } else {
      const int64_t segmentDurationUs =
          representation.segmentDuration * 1'000'000 / representation.timescale;
      const int64_t nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::system_clock::now().time_since_epoch()).count();
      const int64_t elapsedUs = std::max<int64_t>(0,
          (nowMs - manifest.availabilityStartTimeMs) * 1000);
      const int64_t liveEdgeUs = std::max<int64_t>(0,
          elapsedUs - manifest.suggestedPresentationDelayUs);
      const int64_t windowUs = manifest.timeShiftBufferDepthUs > 0
          ? manifest.timeShiftBufferDepthUs
          : segmentDurationUs * 3;
      const int64_t firstIndex = manifest.availabilityStartTimeMs >= 0
          ? std::max<int64_t>(0, (liveEdgeUs - windowUs) / segmentDurationUs)
          : 0;
      const int64_t lastIndex = manifest.availabilityStartTimeMs >= 0
          ? std::max<int64_t>(firstIndex, liveEdgeUs / segmentDurationUs - 1)
          : 0;
      representation.segmentCount = std::min<int64_t>(10'000, lastIndex - firstIndex + 1);
      for (int64_t offset = 0; offset < representation.segmentCount; ++offset) {
        const int64_t index = firstIndex + offset;
        const int64_t time = index * representation.segmentDuration;
        representation.segmentUrls.push_back(DashManifestParser::resolveUrl(representation.baseUrl,
            substitute(representation.mediaTemplate, representation,
                representation.startNumber + index, time)));
        representation.segmentStartTimesUs.push_back(index * segmentDurationUs);
        representation.segmentDurationsUs.push_back(segmentDurationUs);
      }
    }
  }
}

void buildSegmentList(const XmlNode* segmentList, DashRepresentation& representation) {
  if (segmentList == nullptr) return;
  applyAvailability(segmentList, representation);
  const int64_t listTimescale = parseInt64(attribute(*segmentList, "timescale"), 0);
  if (listTimescale > 0) representation.timescale = listTimescale;
  const int64_t listDuration = parseInt64(attribute(*segmentList, "duration"), 0);
  int64_t initRangeStart = -1;
  int64_t initRangeLength = -1;
  if (const XmlNode* initialization = child(*segmentList, "Initialization");
      initialization != nullptr) {
    const std::string sourceUrl = attribute(*initialization, "sourceURL");
    if (!sourceUrl.empty()) {
      representation.initializationUrl =
          DashManifestParser::resolveUrl(representation.baseUrl, sourceUrl);
    }
    const std::string range = attribute(*initialization, "range");
    const size_t dash = range.find('-');
    if (dash != std::string::npos) {
      initRangeStart = std::strtoll(range.substr(0, dash).c_str(), nullptr, 10);
      initRangeLength = std::strtoll(range.substr(dash + 1).c_str(), nullptr, 10) -
          initRangeStart + 1;
    }
  }
  int64_t listStartUs = 0;
  for (const XmlNode* segment : children(*segmentList, "SegmentURL")) {
    const std::string media = attribute(*segment, "media");
    if (media.empty()) continue;
    representation.segmentUrls.push_back(
        DashManifestParser::resolveUrl(representation.baseUrl, media));
    const std::string mediaRange = attribute(*segment, "mediaRange");
    const size_t rangeDash = mediaRange.find('-');
    if (rangeDash != std::string::npos) {
      const int64_t start = std::strtoll(mediaRange.substr(0, rangeDash).c_str(), nullptr, 10);
      const int64_t end = std::strtoll(mediaRange.substr(rangeDash + 1).c_str(), nullptr, 10);
      representation.segmentRangeStarts.push_back(start);
      representation.segmentRangeLengths.push_back(end - start + 1);
    } else {
      representation.segmentRangeStarts.push_back(-1);
      representation.segmentRangeLengths.push_back(-1);
    }
    const int64_t durationUs = listDuration > 0 && representation.timescale > 0
        ? listDuration * 1'000'000 / representation.timescale
        : 1'000'000;
    representation.segmentDurationsUs.push_back(durationUs);
    representation.segmentStartTimesUs.push_back(listStartUs);
    listStartUs += durationUs;
  }
  if (initRangeStart >= 0 && initRangeLength > 0) {
    if (representation.initializationUrl.empty() && !representation.segmentUrls.empty()) {
      representation.initializationUrl = representation.segmentUrls.front();
    }
    representation.initializationRangeStart = initRangeStart;
    representation.initializationRangeLength = initRangeLength;
  }
  representation.segmentCount = static_cast<int64_t>(representation.segmentUrls.size());
}

void buildSegmentBase(const XmlNode* segmentBase, DashRepresentation& representation) {
  if (segmentBase == nullptr) return;
  applyAvailability(segmentBase, representation);
  const int64_t timescale = parseInt64(attribute(*segmentBase, "timescale"), 0);
  if (timescale > 0) representation.timescale = timescale;
  const int64_t pto = parseInt64(attribute(*segmentBase, "presentationTimeOffset"), 0);
  if (pto > 0 && representation.timescale > 0) {
    representation.presentationTimeOffsetUs = pto * 1'000'000 / representation.timescale;
  }
  const std::string indexRange = attribute(*segmentBase, "indexRange");
  const size_t dash = indexRange.find('-');
  if (dash != std::string::npos) {
    representation.indexRangeStart = std::strtoll(indexRange.substr(0, dash).c_str(), nullptr, 10);
    representation.indexRangeLength =
        std::strtoll(indexRange.substr(dash + 1).c_str(), nullptr, 10) -
        representation.indexRangeStart + 1;
  }
  if (const XmlNode* initialization = child(*segmentBase, "Initialization");
      initialization != nullptr) {
    const std::string range = attribute(*initialization, "range");
    const size_t at = range.find('-');
    if (at != std::string::npos && !representation.singleFileUrl.empty()) {
      representation.initializationUrl = representation.singleFileUrl;
      representation.initializationRangeStart =
          std::strtoll(range.substr(0, at).c_str(), nullptr, 10);
      representation.initializationRangeLength =
          std::strtoll(range.substr(at + 1).c_str(), nullptr, 10) -
          representation.initializationRangeStart + 1;
    }
  }
}

const XmlNode* firstBase(const XmlNode& parent, const XmlNode& childNode) {
  const XmlNode* base = child(childNode, "BaseURL");
  return base != nullptr ? base : child(parent, "BaseURL");
}

} // namespace

int64_t parseDateTimeMs(const std::string& value) {
  int year = 0;
  int month = 0;
  int day = 0;
  int hour = 0;
  int minute = 0;
  int second = 0;
  if (std::sscanf(value.c_str(), "%d-%d-%dT%d:%d:%d", &year, &month, &day, &hour,
          &minute, &second) != 6) {
    return -1;
  }
  std::tm time{};
  time.tm_year = year - 1900;
  time.tm_mon = month - 1;
  time.tm_mday = day;
  time.tm_hour = hour;
  time.tm_min = minute;
  time.tm_sec = second;
#ifdef _WIN32
  const std::time_t seconds = _mkgmtime(&time);
#else
  const std::time_t seconds = timegm(&time);
#endif
  return seconds < 0 ? -1 : static_cast<int64_t>(seconds) * 1000;
}

std::string DashManifestParser::resolveUrl(const std::string& baseUrl, const std::string& uri) {
  if (uri.empty()) {
    return {};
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

int64_t DashManifestParser::parseUtcDateTimeMs(const std::string& value) {
  return parseDateTimeMs(value);
}

DashManifest parseDashXml(const std::string& url, const std::string& content) {
  DashManifest manifest;
  const auto document = XmlParser::parse(content);
  if (!document.has_value()) {
    return manifest;
  }
  const XmlNode* mpd = &document.value();
  if (localName(mpd->name) != "MPD") {
    for (const auto& childNode : mpd->children) {
      if (localName(childNode.name) == "MPD") {
        mpd = &childNode;
        break;
      }
    }
  }
  if (localName(mpd->name) != "MPD") {
    return manifest;
  }

  manifest.durationUs = parseDurationUs(attribute(*mpd, "mediaPresentationDuration"));
  manifest.dynamic = attribute(*mpd, "type") == "dynamic";
  manifest.availabilityStartTimeMs =
      DashManifestParser::parseUtcDateTimeMs(attribute(*mpd, "availabilityStartTime"));
  manifest.availabilityEndTimeMs =
      DashManifestParser::parseUtcDateTimeMs(attribute(*mpd, "availabilityEndTime"));
  manifest.publishTimeMs = DashManifestParser::parseUtcDateTimeMs(attribute(*mpd, "publishTime"));
  manifest.minimumUpdatePeriodUs = parseDurationUs(attribute(*mpd, "minimumUpdatePeriod"));
  manifest.timeShiftBufferDepthUs = parseDurationUs(attribute(*mpd, "timeShiftBufferDepth"));
  manifest.suggestedPresentationDelayUs =
      parseDurationUs(attribute(*mpd, "suggestedPresentationDelay"));

  if (const XmlNode* location = child(*mpd, "Location"); location != nullptr) {
    manifest.location = DashManifestParser::resolveUrl(url, trim(location->text));
  }
  if (const XmlNode* program = child(*mpd, "ProgramInformation"); program != nullptr) {
    if (const XmlNode* title = child(*program, "Title"); title != nullptr) {
      manifest.programInformation.title = trim(title->text);
    }
    if (const XmlNode* source = child(*program, "Source"); source != nullptr) {
      manifest.programInformation.source = trim(source->text);
    }
    if (const XmlNode* copyright = child(*program, "Copyright"); copyright != nullptr) {
      manifest.programInformation.copyright = trim(copyright->text);
    }
    if (const XmlNode* language = child(*program, "Lang"); language != nullptr) {
      manifest.programInformation.language = trim(language->text);
    }
    if (const XmlNode* more = child(*program, "MoreInformationURL"); more != nullptr) {
      manifest.programInformation.moreInformationUrl = trim(more->text);
    }
  }
  std::string baseUrl = url;
  if (const XmlNode* base = child(*mpd, "BaseURL"); base != nullptr) {
    baseUrl = DashManifestParser::resolveUrl(url, trim(base->text));
  }
  for (const XmlNode* utc : children(*mpd, "UTCTiming")) {
    DashUtcTiming timing;
    timing.schemeIdUri = attribute(*utc, "schemeIdUri");
    timing.value = attribute(*utc, "value");
    manifest.utcTimings.push_back(timing);
    if (manifest.utcTimingSchemeIdUri.empty()) {
      manifest.utcTimingSchemeIdUri = timing.schemeIdUri;
      manifest.utcTimingValue = timing.value;
    }
  }
  if (const XmlNode* description = child(*mpd, "ServiceDescription");
      description != nullptr) {
    manifest.serviceDescription.present = true;
    if (const XmlNode* latency = child(*description, "Latency"); latency != nullptr) {
      const std::string target = attribute(*latency, "target");
      if (!target.empty()) {
        manifest.serviceDescription.targetLatencySeconds = std::strtod(target.c_str(), nullptr);
      }
      manifest.serviceDescription.latencyType = attribute(*latency, "type");
    }
    if (const XmlNode* rate = child(*description, "PlaybackRate"); rate != nullptr) {
      const std::string min = attribute(*rate, "min");
      const std::string max = attribute(*rate, "max");
      if (!min.empty()) manifest.serviceDescription.minPlaybackRate = std::strtod(min.c_str(), nullptr);
      if (!max.empty()) manifest.serviceDescription.maxPlaybackRate = std::strtod(max.c_str(), nullptr);
    }
  }
  const XmlNode* manifestTemplate = child(*mpd, "SegmentTemplate");
  const XmlNode* manifestTimeline = child(*mpd, "SegmentTimeline");
  const XmlNode* manifestSegmentBase = child(*mpd, "SegmentBase");
  const XmlNode* manifestSegmentList = child(*mpd, "SegmentList");

  struct PeriodInfo {
    const XmlNode* node = nullptr;
    int64_t startUs = 0;
    int64_t durationUs = 0;
    std::string baseUrl;
  };
  std::vector<PeriodInfo> periods;
  int64_t lastStart = 0;
  int64_t lastDuration = 0;
  for (const XmlNode* period : children(*mpd, "Period")) {
    PeriodInfo info;
    info.node = period;
    const std::string startText = attribute(*period, "start");
    info.startUs = startText.empty() ? lastStart + lastDuration : parseDurationUs(startText);
    info.durationUs = parseDurationUs(attribute(*period, "duration"));
    info.baseUrl = nodeBase(*period, baseUrl);
    lastStart = info.startUs;
    lastDuration = info.durationUs;
    periods.push_back(std::move(info));
  }
  for (size_t i = 0; i < periods.size(); ++i) {
    if (periods[i].durationUs <= 0) {
      const int64_t next = i + 1 < periods.size() ? periods[i + 1].startUs : manifest.durationUs;
      if (next > periods[i].startUs) periods[i].durationUs = next - periods[i].startUs;
    }
  }

  for (const auto& period : periods) {
    DashPeriod modelPeriod;
    modelPeriod.id = attribute(*period.node, "id");
    modelPeriod.startUs = period.startUs;
    modelPeriod.durationUs = period.durationUs;
    const XmlNode* periodTemplate = child(*period.node, "SegmentTemplate");
    const XmlNode* periodTimeline = child(*period.node, "SegmentTimeline");
    const XmlNode* periodSegmentBase = child(*period.node, "SegmentBase");
    const XmlNode* periodSegmentList = child(*period.node, "SegmentList");
    for (const XmlNode* eventStream : children(*period.node, "EventStream")) {
      const std::string scheme = attribute(*eventStream, "schemeIdUri");
      const std::string value = attribute(*eventStream, "value");
      const int64_t timescale = parseInt64(attribute(*eventStream, "timescale"), 1);
      for (const XmlNode* eventNode : children(*eventStream, "Event")) {
        DashEvent event;
        event.schemeIdUri = scheme;
        event.value = value;
        event.id = attribute(*eventNode, "id");
        event.periodStartUs = period.startUs;
        const int64_t ticks = parseInt64(attribute(*eventNode, "presentationTime"), 0);
        event.presentationTimeUs = period.startUs +
            (timescale > 0 ? ticks * 1'000'000 / timescale : ticks);
        const int64_t durationTicks = parseInt64(attribute(*eventNode, "duration"), 0);
        event.durationUs =
            timescale > 0 ? durationTicks * 1'000'000 / timescale : durationTicks;
        event.messageData = trim(eventNode->text);
        manifest.events.push_back(std::move(event));
      }
    }
    for (const XmlNode* adaptation : children(*period.node, "AdaptationSet")) {
      const auto adaptationBases = nodeBases(*adaptation, period.baseUrl);
      const std::string adaptationBase = adaptationBases.front();
      const std::string adaptationMime = attribute(*adaptation, "mimeType");
      const std::string adaptationCodecs = attribute(*adaptation, "codecs");
      const std::string adaptationLanguage = attribute(*adaptation, "lang");
      const XmlNode* adaptationLabel = child(*adaptation, "Label");
      const std::string adaptationLabelText =
          adaptationLabel != nullptr ? trim(adaptationLabel->text) : std::string();
      std::string adaptationRole;
      if (const XmlNode* role = child(*adaptation, "Role"); role != nullptr) {
        adaptationRole = attribute(*role, "value");
      }
      std::string adaptationAccessibility;
      if (const XmlNode* accessibility = child(*adaptation, "Accessibility");
          accessibility != nullptr) {
        adaptationAccessibility = attribute(*accessibility, "value");
        if (adaptationAccessibility.empty()) {
          adaptationAccessibility = attribute(*accessibility, "schemeIdUri");
        }
      }
      std::string adaptationSelectionSet = attribute(*adaptation, "selectionSet");
      DashAdaptationSet modelAdaptation;
      modelAdaptation.id = attribute(*adaptation, "id");
      modelAdaptation.group = attribute(*adaptation, "group");
      modelAdaptation.mimeType = adaptationMime;
      modelAdaptation.codecs = adaptationCodecs;
      modelAdaptation.language = adaptationLanguage;
      modelAdaptation.label = adaptationLabelText;
      modelAdaptation.role = adaptationRole;
      modelAdaptation.accessibility = adaptationAccessibility;
      modelAdaptation.selectionSet = adaptationSelectionSet;
      const XmlNode* adaptationTemplate = child(*adaptation, "SegmentTemplate");
      const XmlNode* adaptationTimeline = child(*adaptation, "SegmentTimeline");
      const XmlNode* adaptationSegmentBase = child(*adaptation, "SegmentBase");
      const XmlNode* adaptationSegmentList = child(*adaptation, "SegmentList");
      const auto adaptationProtections = children(*adaptation, "ContentProtection");
      for (const XmlNode* representationNode : children(*adaptation, "Representation")) {
        DashRepresentation representation;
        representation.id = attribute(*representationNode, "id");
        applyAvailability(period.node, representation);
        applyAvailability(adaptation, representation);
        applyAvailability(representationNode, representation);
        representation.periodStartUs = period.startUs;
        representation.periodDurationUs = period.durationUs;
        representation.mimeType = attribute(*representationNode, "mimeType");
        if (representation.mimeType.empty()) representation.mimeType = adaptationMime;
        representation.codecs = attribute(*representationNode, "codecs");
        if (representation.codecs.empty()) representation.codecs = adaptationCodecs;
        representation.language = attribute(*representationNode, "lang");
        if (representation.language.empty()) representation.language = adaptationLanguage;
        representation.label = adaptationLabelText;
        representation.role = adaptationRole;
        representation.accessibility = adaptationAccessibility;
        representation.selectionSet = adaptationSelectionSet;
        representation.bandwidth = parseInt(attribute(*representationNode, "bandwidth"));
        representation.width = parseInt(attribute(*representationNode, "width"));
        representation.height = parseInt(attribute(*representationNode, "height"));
        const bool representationHasBase =
            child(*representationNode, "BaseURL") != nullptr;
        representation.baseUrl = nodeBase(*representationNode, adaptationBase);
        representation.baseUrls =
            representationHasBase ? nodeBases(*representationNode, adaptationBase)
                                  : adaptationBases;
        if (const XmlNode* base = child(*representationNode, "BaseURL"); base != nullptr) {
          representation.singleFileUrl = DashManifestParser::resolveUrl(adaptationBase, trim(base->text));
        }
        representation.baseUrl = representation.baseUrl.empty() ? adaptationBase
                                                                 : representation.baseUrl;

        for (const XmlNode* protection : adaptationProtections) {
          DrmSchemeInitData scheme;
          scheme.type = attribute(*protection, "schemeIdUri");
          const std::string value = attribute(*protection, "value");
          scheme.data.assign(value.begin(), value.end());
          const std::string kid = attribute(*protection, "cenc:default_KID");
          if (!kid.empty()) scheme.keyId = parseKid(kid);
          if (const XmlNode* pssh = child(*protection, "pssh"); pssh != nullptr) {
            const auto data = decodeBase64(trim(pssh->text));
            if (!data.empty()) scheme.data = data;
          } else if (const XmlNode* pro = child(*protection, "pro"); pro != nullptr &&
              scheme.data.size() <= 3) {
            const auto data = decodeBase64(trim(pro->text));
            if (!data.empty()) scheme.data = data;
          }
          representation.drmInitData.add(std::move(scheme));
        }
        appendContentProtection(*representationNode, representation);

        const XmlNode* templateNode = child(*representationNode, "SegmentTemplate");
        if (templateNode == nullptr) templateNode = adaptationTemplate;
        if (templateNode == nullptr) templateNode = periodTemplate;
        if (templateNode == nullptr) templateNode = manifestTemplate;
        const XmlNode* timeline = child(*representationNode, "SegmentTimeline");
        if (timeline == nullptr && templateNode != nullptr) {
          timeline = child(*templateNode, "SegmentTimeline");
        }
        if (timeline == nullptr && adaptationTemplate != nullptr) {
          timeline = child(*adaptationTemplate, "SegmentTimeline");
        }
        if (timeline == nullptr) timeline = adaptationTimeline;
        if (timeline == nullptr) timeline = periodTimeline;
        if (timeline == nullptr) timeline = manifestTimeline;
        const XmlNode* segmentList = child(*representationNode, "SegmentList");
        if (segmentList == nullptr) segmentList = adaptationSegmentList;
        if (segmentList == nullptr) segmentList = periodSegmentList;
        if (segmentList == nullptr) segmentList = manifestSegmentList;
        const XmlNode* segmentBase = child(*representationNode, "SegmentBase");
        if (segmentBase == nullptr) segmentBase = adaptationSegmentBase;
        if (segmentBase == nullptr) segmentBase = periodSegmentBase;
        if (segmentBase == nullptr) segmentBase = manifestSegmentBase;

        buildSegmentTemplate(templateNode, representation, timeline, manifest);
        buildSegmentBase(segmentBase, representation);
        buildSegmentList(segmentList, representation);
        if (representation.segmentUrls.empty() && !representation.singleFileUrl.empty()) {
          representation.segmentUrls.push_back(representation.singleFileUrl);
          representation.segmentCount = 1;
          representation.segmentDurationsUs = {representation.periodDurationUs > 0
              ? representation.periodDurationUs
              : manifest.durationUs};
          representation.segmentTimesUs = {0};
          if (representation.indexRangeLength <= 0 &&
              representation.initializationUrl == representation.singleFileUrl) {
            representation.initializationUrl.clear();
            representation.initializationRangeStart = -1;
            representation.initializationRangeLength = -1;
          }
        }
        modelAdaptation.width = std::max(modelAdaptation.width, representation.width);
        modelAdaptation.height = std::max(modelAdaptation.height, representation.height);
        modelAdaptation.representations.push_back(representation);
        manifest.representations.push_back(std::move(representation));
      }
      modelPeriod.adaptationSets.push_back(std::move(modelAdaptation));
    }
    manifest.periods.push_back(std::move(modelPeriod));
  }
  return manifest;
}

DashManifest DashManifestParser::parse(const std::string& url, const std::string& content) {
  return parseDashXml(url, content);
}

} // namespace coral
