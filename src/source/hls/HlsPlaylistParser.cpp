#include <coral/drm/DrmKeySystem.h>
#include <coral/source/hls/HlsPlaylist.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace coral {
namespace {

std::string drmSchemeType(const std::string& method, const std::string& keyFormat) {
  const DrmKeySystem keySystem = drmKeySystemForName(keyFormat);
  if (keySystem == DrmKeySystem::kPlayReady || keySystem == DrmKeySystem::kWidevine) {
    return drmKeySystemUri(keySystem);
  }
  if (method == "AES-128") {
    return {};
  }
  return "hls/" + method;
}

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

int64_t parseProgramDateTimeMs(const std::string& value) {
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
std::unordered_map<std::string, std::string> parseAttributes(const std::string& text) {
  std::unordered_map<std::string, std::string> attributes;
  size_t offset = 0;
  while (offset < text.size()) {
    const size_t equals = text.find('=', offset);
    if (equals == std::string::npos) {
      break;
    }
    std::string key = trim(text.substr(offset, equals - offset));
    size_t valueStart = equals + 1;
    while (valueStart < text.size() && std::isspace(static_cast<unsigned char>(text[valueStart])) != 0) {
      ++valueStart;
    }
    std::string value;
    if (valueStart < text.size() && text[valueStart] == '"') {
      const size_t quote = text.find('"', valueStart + 1);
      if (quote == std::string::npos) {
        break;
      }
      value = text.substr(valueStart + 1, quote - valueStart - 1);
      offset = quote + 1;
    } else {
      const size_t comma = text.find(',', valueStart);
      value = trim(text.substr(valueStart, comma == std::string::npos ? std::string::npos : comma - valueStart));
      offset = comma == std::string::npos ? text.size() : comma + 1;
    }
    if (!key.empty()) {
      attributes[key] = value;
    }
    if (offset < text.size() && text[offset] == ',') {
      ++offset;
    }
  }
  return attributes;
}

int64_t parseSecondsToUs(const std::string& value) {
  const double seconds = std::strtod(value.c_str(), nullptr);
  return seconds > 0 ? static_cast<int64_t>(seconds * 1'000'000.0) : 0;
}

int parseInteger(const std::string& value) {
  return static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
}

bool startsWith(const std::string& value, const char* prefix) {
  return value.rfind(prefix, 0) == 0;
}

std::string attribute(const std::unordered_map<std::string, std::string>& attributes, const char* key) {
  const auto found = attributes.find(key);
  return found == attributes.end() ? std::string() : found->second;
}

std::string normalizeUrlPath(const std::string& url) {
  const size_t scheme = url.find("://");
  if (scheme == std::string::npos) {
    return url;
  }
  const size_t pathStart = url.find('/', scheme + 3);
  if (pathStart == std::string::npos) {
    return url;
  }
  const size_t queryStart = url.find('?', pathStart);
  const std::string prefix = url.substr(0, pathStart);
  const std::string path = url.substr(pathStart,
      queryStart == std::string::npos ? std::string::npos : queryStart - pathStart);
  const std::string suffix = queryStart == std::string::npos ? std::string() : url.substr(queryStart);
  std::vector<std::string> segments;
  size_t position = 1;
  while (position <= path.size()) {
    const size_t slash = path.find('/', position);
    const std::string segment =
        path.substr(position, slash == std::string::npos ? std::string::npos : slash - position);
    if (segment == "..") {
      if (!segments.empty()) segments.pop_back();
    } else if (!segment.empty() && segment != ".") {
      segments.push_back(segment);
    }
    if (slash == std::string::npos) break;
    position = slash + 1;
  }
  std::string normalized = prefix + "/";
  for (size_t i = 0; i < segments.size(); ++i) {
    if (i > 0) normalized += "/";
    normalized += segments[i];
  }
  return normalized + suffix;
}

} // namespace

std::string HlsPlaylistParser::resolveUrl(const std::string& baseUrl, const std::string& uri) {
  if (uri.empty()) {
    return {};
  }
  if (startsWith(uri, "http://") || startsWith(uri, "https://") || startsWith(uri, "file://")) {
    return uri;
  }
  if (startsWith(uri, "//")) {
    const size_t scheme = baseUrl.find("://");
    return scheme == std::string::npos ? uri : baseUrl.substr(0, scheme + 1) + uri;
  }
  const size_t scheme = baseUrl.find("://");
  if (startsWith(uri, "/")) {
    if (scheme == std::string::npos) {
      return uri;
    }
    const size_t authorityEnd = baseUrl.find('/', scheme + 3);
    return authorityEnd == std::string::npos
               ? baseUrl + uri
               : baseUrl.substr(0, authorityEnd) + uri;
  }
  const size_t slash = baseUrl.find_last_of("/\\");
  return slash == std::string::npos
      ? uri
      : normalizeUrlPath(baseUrl.substr(0, slash + 1) + uri);
}

std::string queryParameter(const std::string& url, const std::string& name) {
  const size_t query = url.find('?');
  if (query == std::string::npos) {
    return {};
  }
  const std::string text = url.substr(query + 1);
  size_t position = 0;
  while (position <= text.size()) {
    const size_t ampersand = text.find('&', position);
    const std::string pair =
        text.substr(position, ampersand == std::string::npos ? std::string::npos : ampersand - position);
    const size_t equals = pair.find('=');
    if ((equals == std::string::npos ? pair : pair.substr(0, equals)) == name) {
      return equals == std::string::npos ? std::string() : pair.substr(equals + 1);
    }
    if (ampersand == std::string::npos) {
      break;
    }
    position = ampersand + 1;
  }
  return {};
}

std::string substituteVariables(const std::string& text,
    const std::map<std::string, std::string>& variables) {
  std::string result = text;
  for (const auto& [name, value] : variables) {
    const std::string token = "{$" + name + "}";
    size_t position = 0;
    while ((position = result.find(token, position)) != std::string::npos) {
      result.replace(position, token.size(), value);
      position += value.size();
    }
  }
  return result;
}

HlsPlaylist HlsPlaylistParser::parse(const std::string& url, const std::string& content,
    const std::map<std::string, std::string>& inheritedVariables) {
  HlsPlaylist playlist;
  playlist.variables = inheritedVariables;
  std::istringstream stream(content);
  std::string line;
  std::string pendingStreamInf;
  int64_t pendingDurationUs = 0;
  bool hasPendingDuration = false;
  HlsKey currentKey;
  DrmInitData currentDrmInitData;
  std::vector<HlsPart> pendingParts;
  HlsPreloadHint pendingPreloadHint;
  bool pendingDiscontinuity = false;
  bool pendingGap = false;
  int64_t segmentDiscontinuitySequence = 0;
  int64_t pendingProgramDateTimeMs = -1;
  int64_t pendingRangeLength = -1;
  int64_t pendingRangeStart = -1;
  int64_t nextRangeStart = 0;
  std::string currentMapUri;
  int64_t currentMapRangeStart = -1;
  int64_t currentMapRangeLength = -1;

  while (std::getline(stream, line)) {
    line = substituteVariables(trim(line), playlist.variables);
    if (line.empty()) {
      continue;
    }
    if (startsWith(line, "#EXT-X-DEFINE:")) {
      const auto attributes = parseAttributes(line.substr(std::string("#EXT-X-DEFINE:").size()));
      const std::string imported = attribute(attributes, "IMPORT");
      if (!imported.empty()) {
        playlist.importedVariables.push_back(imported);
        continue;
      }
      std::string name = attribute(attributes, "NAME");
      std::string value = attribute(attributes, "VALUE");
      const std::string queryName = attribute(attributes, "QUERYPARAM");
      if (!queryName.empty()) {
        if (name.empty()) {
          name = queryName;
        }
        value = queryParameter(url, queryName);
      }
      if (!name.empty() && !value.empty()) {
        playlist.variables[name] = value;
      }
      continue;
    }
    if (startsWith(line, "#EXT-X-VERSION:")) {
      playlist.version = parseInteger(line.substr(std::string("#EXT-X-VERSION:").size()));
      continue;
    }
    if (line == "#EXT-X-I-FRAMES-ONLY") {
      playlist.iFramesOnly = true;
      continue;
    }
    if (startsWith(line, "#EXT-X-DATERANGE:")) {
      const auto attributes = parseAttributes(
          line.substr(std::string("#EXT-X-DATERANGE:").size()));
      HlsDateRange range;
      range.id = attribute(attributes, "ID");
      range.className = attribute(attributes, "CLASS");
      range.startDate = attribute(attributes, "START-DATE");
      range.endDate = attribute(attributes, "END-DATE");
      range.durationUs = parseSecondsToUs(attribute(attributes, "DURATION"));
      range.plannedDurationUs = parseSecondsToUs(attribute(attributes, "PLANNED-DURATION"));
      range.xClientAttribute = attribute(attributes, "X-CLIENT-ATTRIBUTE");
      for (const auto& [key, value] : attributes) {
        range.attributes[key] = value;
      }
      if (!range.id.empty()) {
        playlist.dateRanges.push_back(std::move(range));
      }
      continue;
    }
    if (line == "#EXT-X-INDEPENDENT-SEGMENTS") {
      playlist.independentSegments = true;
      continue;
    }
    if (startsWith(line, "#EXT-X-CONTENT-STEERING:")) {
      const auto attributes = parseAttributes(
          line.substr(std::string("#EXT-X-CONTENT-STEERING:").size()));
      playlist.contentSteering.serverUri =
          resolveUrl(url, attribute(attributes, "SERVER-URI"));
      playlist.contentSteering.pathwayId = attribute(attributes, "PATHWAY-ID");
      playlist.hasContentSteering = !playlist.contentSteering.serverUri.empty();
      continue;
    }
    if (startsWith(line, "#EXT-X-SKIP:")) {
      const auto attributes = parseAttributes(line.substr(std::string("#EXT-X-SKIP:").size()));
      playlist.skippedSegments =
          std::strtoll(attribute(attributes, "SKIPPED-SEGMENTS").c_str(), nullptr, 10);
      continue;
    }
    if (startsWith(line, "#EXT-X-RENDITION-REPORT:")) {
      const auto attributes = parseAttributes(
          line.substr(std::string("#EXT-X-RENDITION-REPORT:").size()));
      HlsRenditionReport report;
      report.uri = resolveUrl(url, attribute(attributes, "URI"));
      report.lastMediaSequence =
          std::strtoll(attribute(attributes, "LAST-MSN").c_str(), nullptr, 10);
      report.lastPart = std::strtoll(attribute(attributes, "LAST-PART").c_str(), nullptr, 10);
      if (!report.uri.empty()) {
        playlist.renditionReports.push_back(std::move(report));
      }
      continue;
    }
    if (startsWith(line, "#EXT-X-SESSION-DATA:")) {
      const auto attributes = parseAttributes(
          line.substr(std::string("#EXT-X-SESSION-DATA:").size()));
      HlsSessionData data;
      data.dataId = attribute(attributes, "DATA-ID");
      data.value = attribute(attributes, "VALUE");
      data.language = attribute(attributes, "LANGUAGE");
      data.uri = resolveUrl(url, attribute(attributes, "URI"));
      if (!data.dataId.empty()) {
        playlist.sessionData.push_back(std::move(data));
      }
      continue;
    }
    if (startsWith(line, "#EXT-X-I-FRAME-STREAM-INF:")) {
      const auto attributes = parseAttributes(
          line.substr(std::string("#EXT-X-I-FRAME-STREAM-INF:").size()));
      HlsIFrameVariant variant;
      variant.uri = resolveUrl(url, attribute(attributes, "URI"));
      variant.bandwidth = std::strtoll(attribute(attributes, "BANDWIDTH").c_str(), nullptr, 10);
      variant.averageBandwidth = std::strtoll(
          attribute(attributes, "AVERAGE-BANDWIDTH").c_str(), nullptr, 10);
      variant.frameRate = std::strtod(attribute(attributes, "FRAME-RATE").c_str(), nullptr);
      variant.videoRange = attribute(attributes, "VIDEO-RANGE");
      variant.hdcpLevel = attribute(attributes, "HDCP-LEVEL");
      variant.score = std::strtod(attribute(attributes, "SCORE").c_str(), nullptr);
      variant.closedCaptions = attribute(attributes, "CLOSED-CAPTIONS");
      variant.codecs = attribute(attributes, "CODECS");
      const std::string resolution = attribute(attributes, "RESOLUTION");
      const size_t x = resolution.find('x');
      if (x != std::string::npos) {
        variant.width = std::atoi(resolution.substr(0, x).c_str());
        variant.height = std::atoi(resolution.substr(x + 1).c_str());
      }
      if (!variant.uri.empty()) {
        playlist.iFrameVariants.push_back(std::move(variant));
        playlist.master = true;
      }
      continue;
    }
    if (startsWith(line, "#EXT-X-STREAM-INF:")) {
      pendingStreamInf = line.substr(std::string("#EXT-X-STREAM-INF:").size());
      playlist.master = true;
      continue;
    }
    if (startsWith(line, "#EXTINF:")) {
      const std::string value = line.substr(std::string("#EXTINF:").size());
      const size_t comma = value.find(',');
      pendingDurationUs = parseSecondsToUs(trim(comma == std::string::npos ? value : value.substr(0, comma)));
      hasPendingDuration = true;
      continue;
    }
    if (startsWith(line, "#EXT-X-PROGRAM-DATE-TIME:")) {
      pendingProgramDateTimeMs = parseProgramDateTimeMs(
          trim(line.substr(std::string("#EXT-X-PROGRAM-DATE-TIME:").size())));
      continue;
    }
    if (line == "#EXT-X-DISCONTINUITY") {
      pendingDiscontinuity = true;
      continue;
    }
    if (line == "#EXT-X-GAP") {
      pendingGap = true;
      continue;
    }
    if (startsWith(line, "#EXT-X-MEDIA-SEQUENCE:")) {
      playlist.mediaSequence = std::strtoll(
          trim(line.substr(std::string("#EXT-X-MEDIA-SEQUENCE:").size())).c_str(), nullptr, 10);
      continue;
    }
    if (startsWith(line, "#EXT-X-DISCONTINUITY-SEQUENCE:")) {
      playlist.discontinuitySequence = std::strtoll(
          trim(line.substr(std::string("#EXT-X-DISCONTINUITY-SEQUENCE:").size())).c_str(),
          nullptr, 10);
      segmentDiscontinuitySequence = playlist.discontinuitySequence;
      continue;
    }
    if (startsWith(line, "#EXT-X-BYTERANGE:")) {
      const std::string value = trim(line.substr(std::string("#EXT-X-BYTERANGE:").size()));
      const size_t at = value.find('@');
      pendingRangeLength = std::strtoll(
          (at == std::string::npos ? value : value.substr(0, at)).c_str(), nullptr, 10);
      if (at != std::string::npos) {
        pendingRangeStart = std::strtoll(value.substr(at + 1).c_str(), nullptr, 10);
      } else {
        pendingRangeStart = nextRangeStart;
      }
      continue;
    }
    if (startsWith(line, "#EXT-X-MAP:")) {
      const auto attributes = parseAttributes(line.substr(std::string("#EXT-X-MAP:").size()));
      currentMapUri = resolveUrl(url, attribute(attributes, "URI"));
      playlist.initializationUri = currentMapUri;
      currentMapRangeStart = -1;
      currentMapRangeLength = -1;
      const std::string initRange = attribute(attributes, "BYTERANGE");
      const size_t initAt = initRange.find('@');
      if (!initRange.empty()) {
        currentMapRangeLength = std::strtoll(
            (initAt == std::string::npos ? initRange : initRange.substr(0, initAt)).c_str(),
            nullptr, 10);
        currentMapRangeStart = initAt == std::string::npos
            ? 0
            : std::strtoll(initRange.substr(initAt + 1).c_str(), nullptr, 10);
        playlist.initializationRangeLength = currentMapRangeLength;
        playlist.initializationRangeStart = currentMapRangeStart;
      }
      continue;
    }
    if (startsWith(line, "#EXT-X-SESSION-KEY:")) {
      const auto attributes = parseAttributes(
          line.substr(std::string("#EXT-X-SESSION-KEY:").size()));
      HlsKey key;
      key.method = attribute(attributes, "METHOD");
      key.uri = resolveUrl(url, attribute(attributes, "URI"));
      key.iv = attribute(attributes, "IV");
      key.keyFormat = attribute(attributes, "KEYFORMAT");
      key.keyFormatVersions = attribute(attributes, "KEYFORMATVERSIONS");
      if (!key.method.empty() && key.method != "NONE") {
        playlist.encrypted = true;
        playlist.sessionKeys.push_back(std::move(key));
      }
      continue;
    }
    if (startsWith(line, "#EXT-X-KEY:")) {
      const auto attributes = parseAttributes(line.substr(std::string("#EXT-X-KEY:").size()));
      HlsKey key;
      key.method = attribute(attributes, "METHOD");
      key.uri = resolveUrl(url, attribute(attributes, "URI"));
      key.iv = attribute(attributes, "IV");
      key.keyFormat = attribute(attributes, "KEYFORMAT");
      key.keyFormatVersions = attribute(attributes, "KEYFORMATVERSIONS");
      if (!key.method.empty() && key.method != "NONE") {
        playlist.encrypted = true;
        playlist.keys.push_back(key);
        currentKey = key;
        DrmSchemeInitData schemeData;
        schemeData.type = drmSchemeType(key.method, key.keyFormat);
        if (!schemeData.type.empty()) {
          schemeData.data.assign(key.uri.begin(), key.uri.end());
          const std::string& iv = key.iv;
          for (size_t i = 0; i + 1 < iv.size(); i += 2) {
            const std::string byteText = iv.substr(i, 2);
            if (byteText == "0x" || byteText == "0X") {
              continue;
            }
            char* end = nullptr;
            const long value = std::strtol(byteText.c_str(), &end, 16);
            if (end != byteText.c_str()) {
              schemeData.keyId.push_back(static_cast<uint8_t>(value));
            }
          }
          playlist.drmInitData.add(schemeData);
          currentDrmInitData = DrmInitData{};
          currentDrmInitData.add(std::move(schemeData));
        } else {
          currentDrmInitData = DrmInitData{};
        }
      } else {
        currentDrmInitData = DrmInitData{};
      }
      continue;
    }
    if (startsWith(line, "#EXT-X-MEDIA:")) {
      const auto attributes = parseAttributes(line.substr(std::string("#EXT-X-MEDIA:").size()));
      HlsRendition rendition;
      rendition.type = attribute(attributes, "TYPE");
      rendition.groupId = attribute(attributes, "GROUP-ID");
      rendition.name = attribute(attributes, "NAME");
      rendition.language = attribute(attributes, "LANGUAGE");
      rendition.uri = resolveUrl(url, attribute(attributes, "URI"));
      rendition.isDefault = attribute(attributes, "DEFAULT") == "YES";
      rendition.autoSelect = attribute(attributes, "AUTOSELECT") == "YES";
      rendition.forced = attribute(attributes, "FORCED") == "YES";
      rendition.channels = attribute(attributes, "CHANNELS");
      rendition.characteristics = attribute(attributes, "CHARACTERISTICS");
      rendition.instreamId = attribute(attributes, "INSTREAM-ID");
      playlist.renditions.push_back(std::move(rendition));
      continue;
    }
    if (startsWith(line, "#EXT-X-SERVER-CONTROL:")) {
      const auto attributes = parseAttributes(
          line.substr(std::string("#EXT-X-SERVER-CONTROL:").size()));
      playlist.canBlockReload = attribute(attributes, "CAN-BLOCK-RELOAD") == "YES";
      playlist.canSkipUntilUs = parseSecondsToUs(attribute(attributes, "CAN-SKIP-UNTIL"));
      playlist.holdBackUs = parseSecondsToUs(attribute(attributes, "HOLD-BACK"));
      playlist.partHoldBackUs = parseSecondsToUs(attribute(attributes, "PART-HOLD-BACK"));
      continue;
    }
    if (startsWith(line, "#EXT-X-PART-INF:")) {
      const auto attributes = parseAttributes(
          line.substr(std::string("#EXT-X-PART-INF:").size()));
      playlist.partTargetDurationUs = parseSecondsToUs(attribute(attributes, "PART-TARGET"));
      continue;
    }
    if (startsWith(line, "#EXT-X-PART:")) {
      const auto attributes = parseAttributes(
          line.substr(std::string("#EXT-X-PART:").size()));
      HlsPart part;
      part.uri = resolveUrl(url, attribute(attributes, "URI"));
      part.durationUs = parseSecondsToUs(attribute(attributes, "DURATION"));
      part.independent = attribute(attributes, "INDEPENDENT") == "YES";
      part.gap = attribute(attributes, "GAP") == "YES";
      const std::string byterange = attribute(attributes, "BYTERANGE");
      if (!byterange.empty()) {
        const size_t at = byterange.find('@');
        part.rangeLength = std::strtoll(
            (at == std::string::npos ? byterange : byterange.substr(0, at)).c_str(),
            nullptr, 10);
        part.rangeStart = at == std::string::npos
            ? 0
            : std::strtoll(byterange.substr(at + 1).c_str(), nullptr, 10);
      }
      pendingParts.push_back(std::move(part));
      continue;
    }
    if (startsWith(line, "#EXT-X-PRELOAD-HINT:")) {
      const auto attributes = parseAttributes(
          line.substr(std::string("#EXT-X-PRELOAD-HINT:").size()));
      pendingPreloadHint.type = attribute(attributes, "TYPE");
      pendingPreloadHint.uri = resolveUrl(url, attribute(attributes, "URI"));
      pendingPreloadHint.rangeStart = parseInteger(attribute(attributes, "BYTERANGE-START"));
      pendingPreloadHint.rangeLength = parseInteger(attribute(attributes, "BYTERANGE-LENGTH"));
      continue;
    }
    if (startsWith(line, "#EXT-X-TARGETDURATION:")) {
      playlist.targetDurationUs = parseSecondsToUs(line.substr(std::string("#EXT-X-TARGETDURATION:").size()));
      continue;
    }
    if (startsWith(line, "#EXT-X-START:")) {
      const auto attributes = parseAttributes(line.substr(std::string("#EXT-X-START:").size()));
      const std::string offset = attribute(attributes, "TIME-OFFSET");
      if (!offset.empty()) {
        playlist.startOffsetUs = static_cast<int64_t>(std::strtod(offset.c_str(), nullptr) * 1'000'000.0);
      }
      playlist.startPrecise = attribute(attributes, "PRECISE") == "YES";
      continue;
    }
    if (line == "#EXT-X-ENDLIST") {
      playlist.endList = true;
      playlist.live = false;
      continue;
    }
    if (startsWith(line, "#EXT-X-PLAYLIST-TYPE:")) {
      playlist.live = line.find("VOD") == std::string::npos;
      continue;
    }
    if (line[0] == '#') {
      continue;
    }

    const std::string resolved = resolveUrl(url, line);
    if (!pendingStreamInf.empty()) {
      const auto attributes = parseAttributes(pendingStreamInf);
      HlsVariant variant;
      variant.uri = resolved;
      variant.bandwidth = std::strtoll(attribute(attributes, "BANDWIDTH").c_str(), nullptr, 10);
      variant.averageBandwidth = std::strtoll(
          attribute(attributes, "AVERAGE-BANDWIDTH").c_str(), nullptr, 10);
      variant.frameRate = std::strtod(attribute(attributes, "FRAME-RATE").c_str(), nullptr);
      variant.videoRange = attribute(attributes, "VIDEO-RANGE");
      variant.hdcpLevel = attribute(attributes, "HDCP-LEVEL");
      variant.score = std::strtod(attribute(attributes, "SCORE").c_str(), nullptr);
      variant.closedCaptions = attribute(attributes, "CLOSED-CAPTIONS");
      variant.codecs = attribute(attributes, "CODECS");
      variant.audioGroupId = attribute(attributes, "AUDIO");
      variant.subtitleGroupId = attribute(attributes, "SUBTITLES");
      variant.pathwayId = attribute(attributes, "PATHWAY-ID");
      const std::string resolution = attribute(attributes, "RESOLUTION");
      const size_t x = resolution.find('x');
      if (x != std::string::npos) {
        variant.width = parseInteger(resolution.substr(0, x));
        variant.height = parseInteger(resolution.substr(x + 1));
      }
      playlist.variants.push_back(std::move(variant));
      pendingStreamInf.clear();
    } else if (hasPendingDuration) {
      HlsSegment segment;
      segment.uri = resolved;
      segment.durationUs = pendingDurationUs;
      segment.key = currentKey;
      segment.sequence = playlist.mediaSequence + static_cast<int64_t>(playlist.segments.size());
      if (pendingDiscontinuity) {
        ++segmentDiscontinuitySequence;
      }
      segment.discontinuity = pendingDiscontinuity;
      segment.discontinuitySequence = segmentDiscontinuitySequence;
      segment.gap = pendingGap;
      segment.initializationUri = currentMapUri;
      segment.initializationRangeStart = currentMapRangeStart;
      segment.initializationRangeLength = currentMapRangeLength;
      segment.programDateTimeMs = pendingProgramDateTimeMs;
      segment.drmInitData = currentDrmInitData;
      segment.parts = std::move(pendingParts);
      pendingParts.clear();
      pendingDiscontinuity = false;
      pendingGap = false;
      pendingProgramDateTimeMs = -1;
      if (pendingRangeLength >= 0) {
        segment.rangeStart = pendingRangeStart;
        segment.rangeLength = pendingRangeLength;
        nextRangeStart = pendingRangeStart + pendingRangeLength;
        pendingRangeLength = -1;
        pendingRangeStart = -1;
      }
      playlist.segments.push_back(std::move(segment));
      pendingDurationUs = 0;
      hasPendingDuration = false;
    }
  }
  if (playlist.master) {
    playlist.live = false;
  } else {
    playlist.live = !playlist.endList;
  }
  if (!pendingParts.empty()) {
    HlsSegment segment;
    segment.key = currentKey;
    segment.sequence = playlist.mediaSequence + static_cast<int64_t>(playlist.segments.size());
    if (pendingDiscontinuity) {
      ++segmentDiscontinuitySequence;
    }
    segment.discontinuity = pendingDiscontinuity;
    segment.discontinuitySequence = segmentDiscontinuitySequence;
    segment.gap = pendingGap;
    segment.initializationUri = currentMapUri;
    segment.initializationRangeStart = currentMapRangeStart;
    segment.initializationRangeLength = currentMapRangeLength;
    segment.drmInitData = currentDrmInitData;
    segment.parts = std::move(pendingParts);
    for (const auto& part : segment.parts) {
      segment.durationUs += part.durationUs;
    }
    playlist.trailingParts = segment.parts;
    playlist.segments.push_back(std::move(segment));
    pendingParts.clear();
  }
  playlist.preloadHint = std::move(pendingPreloadHint);
  if (playlist.preloadHint.type == "PART" && !playlist.preloadHint.uri.empty()) {
    HlsPart preload;
    preload.uri = playlist.preloadHint.uri;
    preload.rangeStart = playlist.preloadHint.rangeStart;
    preload.rangeLength = playlist.preloadHint.rangeLength;
    preload.isPreload = true;
    playlist.trailingParts.push_back(std::move(preload));
  }
  return playlist;
}

} // namespace coral
