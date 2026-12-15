#include "SmoothStreamingInitSegment.h"

#include <algorithm>
#include <cstdint>

namespace coral {
namespace {

using Bytes = std::vector<uint8_t>;

void u16(Bytes& out, const uint16_t value) {
  out.push_back(static_cast<uint8_t>(value >> 8));
  out.push_back(static_cast<uint8_t>(value));
}

void u32(Bytes& out, const uint32_t value) {
  out.push_back(static_cast<uint8_t>(value >> 24));
  out.push_back(static_cast<uint8_t>(value >> 16));
  out.push_back(static_cast<uint8_t>(value >> 8));
  out.push_back(static_cast<uint8_t>(value));
}

void u64(Bytes& out, const uint64_t value) {
  u32(out, static_cast<uint32_t>(value >> 32));
  u32(out, static_cast<uint32_t>(value));
}

void zeros(Bytes& out, const size_t count) { out.insert(out.end(), count, 0); }

Bytes box(const char type[5], const Bytes& payload) {
  Bytes out;
  u32(out, static_cast<uint32_t>(8 + payload.size()));
  out.insert(out.end(), type, type + 4);
  out.insert(out.end(), payload.begin(), payload.end());
  return out;
}

Bytes fullBox(const char type[5], const uint8_t version, const uint32_t flags,
    const Bytes& payload) {
  Bytes body;
  body.push_back(version);
  body.push_back(static_cast<uint8_t>(flags >> 16));
  body.push_back(static_cast<uint8_t>(flags >> 8));
  body.push_back(static_cast<uint8_t>(flags));
  body.insert(body.end(), payload.begin(), payload.end());
  return box(type, body);
}

void appendMatrix(Bytes& out) {
  u32(out, 0x00010000);
  u32(out, 0);
  u32(out, 0);
  u32(out, 0);
  u32(out, 0x00010000);
  u32(out, 0);
  u32(out, 0);
  u32(out, 0);
  u32(out, 0x40000000);
}

Bytes makeMvhd(const int64_t timescale, const int64_t duration) {
  Bytes p;
  u32(p, 0);
  u32(p, 0);
  u32(p, static_cast<uint32_t>(std::max<int64_t>(1, timescale)));
  u32(p, static_cast<uint32_t>(std::max<int64_t>(0, duration)));
  u32(p, 0x00010000);
  u16(p, 0x0100);
  zeros(p, 10);
  appendMatrix(p);
  zeros(p, 24);
  u32(p, 2);
  return fullBox("mvhd", 0, 0, p);
}

Bytes makeTkhd(const int64_t duration, const int width, const int height) {
  Bytes p;
  u32(p, 0);
  u32(p, 0);
  u32(p, 2);
  u32(p, 0);
  u32(p, static_cast<uint32_t>(std::max<int64_t>(0, duration)));
  zeros(p, 8);
  u16(p, 0);
  u16(p, 0);
  u16(p, 0);
  u16(p, 0);
  appendMatrix(p);
  u32(p, static_cast<uint32_t>(width) << 16);
  u32(p, static_cast<uint32_t>(height) << 16);
  return fullBox("tkhd", 0, 7, p);
}

Bytes makeMdhd(const int64_t timescale, const int64_t duration) {
  Bytes p;
  u32(p, 0);
  u32(p, 0);
  u32(p, static_cast<uint32_t>(std::max<int64_t>(1, timescale)));
  u32(p, static_cast<uint32_t>(std::max<int64_t>(0, duration)));
  u16(p, 0x55C4);
  u16(p, 0);
  return fullBox("mdhd", 0, 0, p);
}

Bytes makeHdlr() {
  Bytes p;
  u32(p, 0);
  p.insert(p.end(), {'v', 'i', 'd', 'e'});
  zeros(p, 12);
  const char name[] = "VideoHandler";
  p.insert(p.end(), name, name + sizeof(name));
  return fullBox("hdlr", 0, 0, p);
}

Bytes makeDinf() {
  Bytes url;
  url.push_back(0);
  url.insert(url.end(), {0, 0, 1}); // version 0, flags 1 (self-contained)
  Bytes drefPayload;
  u32(drefPayload, 1);
  Bytes urlBox = fullBox("url ", 0, 1, {});
  drefPayload.insert(drefPayload.end(), urlBox.begin(), urlBox.end());
  Bytes dref = fullBox("dref", 0, 0, drefPayload);
  return box("dinf", dref);
}

Bytes makeAvcC(const std::vector<uint8_t>& codecPrivateData) {
  if (codecPrivateData.size() >= 7 && codecPrivateData[0] == 1) {
    return box("avcC", codecPrivateData);
  }
  std::vector<std::vector<uint8_t>> nalUnits;
  size_t offset = 0;
  while (offset + 3 < codecPrivateData.size()) {
    size_t start = codecPrivateData.size();
    if (codecPrivateData[offset] == 0 && codecPrivateData[offset + 1] == 0) {
      if (codecPrivateData[offset + 2] == 1) {
        start = offset + 3;
      } else if (offset + 3 < codecPrivateData.size() &&
                 codecPrivateData[offset + 2] == 0 && codecPrivateData[offset + 3] == 1) {
        start = offset + 4;
      }
    }
    if (start == codecPrivateData.size()) {
      ++offset;
      continue;
    }
    size_t next = start;
    while (next < codecPrivateData.size()) {
      if (next + 3 <= codecPrivateData.size() &&
          codecPrivateData[next] == 0 && codecPrivateData[next + 1] == 0 &&
          (codecPrivateData[next + 2] == 1 ||
              (codecPrivateData[next + 2] == 0 && codecPrivateData[next + 3] == 1))) {
        break;
      }
      ++next;
    }
    if (next > start) {
      nalUnits.emplace_back(codecPrivateData.begin() + static_cast<std::ptrdiff_t>(start),
          codecPrivateData.begin() + static_cast<std::ptrdiff_t>(next));
    }
    offset = next;
  }
  const std::vector<uint8_t>* sps = nullptr;
  const std::vector<uint8_t>* pps = nullptr;
  for (const auto& nal : nalUnits) {
    if (!nal.empty() && (nal[0] & 0x1F) == 7) {
      sps = &nal;
    } else if (!nal.empty() && (nal[0] & 0x1F) == 8) {
      pps = &nal;
    }
  }
  if (sps == nullptr || sps->size() < 4 || pps == nullptr) {
    return box("avcC", codecPrivateData);
  }
  Bytes avcC;
  avcC.push_back(1);
  avcC.push_back((*sps)[1]);
  avcC.push_back((*sps)[2]);
  avcC.push_back((*sps)[3]);
  avcC.push_back(0xFF);
  avcC.push_back(0xE1);
  u16(avcC, static_cast<uint16_t>(sps->size()));
  avcC.insert(avcC.end(), sps->begin(), sps->end());
  avcC.push_back(1);
  u16(avcC, static_cast<uint16_t>(pps->size()));
  avcC.insert(avcC.end(), pps->begin(), pps->end());
  return box("avcC", avcC);
}

Bytes makeAvc1(const SmoothStreamQuality& quality) {
  Bytes avc1;
  zeros(avc1, 6);
  u16(avc1, 1);
  u16(avc1, 0);
  u16(avc1, 0);
  zeros(avc1, 12);
  u16(avc1, static_cast<uint16_t>(quality.width));
  u16(avc1, static_cast<uint16_t>(quality.height));
  u32(avc1, 0x00480000);
  u32(avc1, 0x00480000);
  u32(avc1, 0);
  u16(avc1, 1);
  zeros(avc1, 32);
  u16(avc1, 0x0018);
  u16(avc1, 0xFFFF);
  const Bytes avcC = makeAvcC(quality.codecPrivateData);
  avc1.insert(avc1.end(), avcC.begin(), avcC.end());
  return box("avc1", avc1);
}

Bytes makeStbl(const SmoothStreamQuality& quality) {
  Bytes stsdPayload;
  u32(stsdPayload, 1);
  const Bytes avc1 = makeAvc1(quality);
  stsdPayload.insert(stsdPayload.end(), avc1.begin(), avc1.end());
  Bytes stbl = fullBox("stsd", 0, 0, stsdPayload);

  Bytes stts;
  u32(stts, 0);
  Bytes sttsBox = fullBox("stts", 0, 0, stts);
  stbl.insert(stbl.end(), sttsBox.begin(), sttsBox.end());

  Bytes stsc;
  u32(stsc, 0);
  Bytes stscBox = fullBox("stsc", 0, 0, stsc);
  stbl.insert(stbl.end(), stscBox.begin(), stscBox.end());

  Bytes stsz;
  u32(stsz, 0);
  u32(stsz, 0);
  Bytes stszBox = fullBox("stsz", 0, 0, stsz);
  stbl.insert(stbl.end(), stszBox.begin(), stszBox.end());

  Bytes stco;
  u32(stco, 0);
  Bytes stcoBox = fullBox("stco", 0, 0, stco);
  stbl.insert(stbl.end(), stcoBox.begin(), stcoBox.end());
  return box("stbl", stbl);
}

Bytes makeMinf(const SmoothStreamQuality& quality) {
  Bytes vmhd;
  u16(vmhd, 0);
  zeros(vmhd, 6);
  Bytes minf = fullBox("vmhd", 0, 1, vmhd);
  const Bytes dinf = makeDinf();
  minf.insert(minf.end(), dinf.begin(), dinf.end());
  const Bytes stbl = makeStbl(quality);
  minf.insert(minf.end(), stbl.begin(), stbl.end());
  return box("minf", minf);
}

Bytes makeTrak(const SmoothStreamIndex& stream, const SmoothStreamQuality& quality,
    const int64_t movieTimescale, const int64_t durationTicks) {
  const int64_t streamDuration = stream.timescale > 0 && movieTimescale > 0
      ? durationTicks * stream.timescale / movieTimescale
      : durationTicks;
  Bytes mdia = makeMdhd(stream.timescale, streamDuration);
  const Bytes hdlr = makeHdlr();
  mdia.insert(mdia.end(), hdlr.begin(), hdlr.end());
  const Bytes minf = makeMinf(quality);
  mdia.insert(mdia.end(), minf.begin(), minf.end());
  Bytes trak = makeTkhd(durationTicks, quality.width, quality.height);
  const Bytes mdiaBox = box("mdia", mdia);
  trak.insert(trak.end(), mdiaBox.begin(), mdiaBox.end());
  return box("trak", trak);
}

Bytes makeTkhdAudio(const int64_t duration) {
  Bytes p;
  u32(p, 0);
  u32(p, 0);
  u32(p, 1);
  u32(p, 0);
  u32(p, static_cast<uint32_t>(std::max<int64_t>(0, duration)));
  zeros(p, 8);
  u16(p, 0);
  u16(p, 0);
  u16(p, 0x0100);
  u16(p, 0);
  appendMatrix(p);
  u32(p, 0);
  u32(p, 0);
  return fullBox("tkhd", 0, 7, p);
}

Bytes makeHdlrAudio() {
  Bytes p;
  u32(p, 0);
  p.insert(p.end(), {'s', 'o', 'u', 'n'});
  zeros(p, 12);
  const char name[] = "SoundHandler";
  p.insert(p.end(), name, name + sizeof(name));
  return fullBox("hdlr", 0, 0, p);
}

Bytes makeEsds(const SmoothStreamQuality& quality) {
  Bytes decoderSpecific = quality.codecPrivateData;
  if (decoderSpecific.empty()) {
    decoderSpecific = {0x12, 0x10};
  }
  Bytes decoderConfig;
  decoderConfig.push_back(0x40); // MPEG-4 audio
  decoderConfig.push_back(0x15); // audio stream
  zeros(decoderConfig, 3);
  u32(decoderConfig, static_cast<uint32_t>(quality.bitrate));
  u32(decoderConfig, static_cast<uint32_t>(quality.bitrate));
  decoderConfig.push_back(0x05);
  decoderConfig.push_back(static_cast<uint8_t>(decoderSpecific.size()));
  decoderConfig.insert(decoderConfig.end(), decoderSpecific.begin(), decoderSpecific.end());

  Bytes es;
  u16(es, 1);
  es.push_back(0);
  es.push_back(0x04);
  es.push_back(static_cast<uint8_t>(decoderConfig.size()));
  es.insert(es.end(), decoderConfig.begin(), decoderConfig.end());
  es.push_back(0x06);
  es.push_back(1);
  es.push_back(2);
  Bytes payload;
  payload.push_back(0x03);
  payload.push_back(static_cast<uint8_t>(es.size()));
  payload.insert(payload.end(), es.begin(), es.end());
  return fullBox("esds", 0, 0, payload);
}

Bytes makeMp4a(const SmoothStreamQuality& quality) {
  Bytes mp4a;
  zeros(mp4a, 6);
  u16(mp4a, 1);
  zeros(mp4a, 8);
  u16(mp4a, static_cast<uint16_t>(std::max(1, quality.channels)));
  u16(mp4a, 16);
  u16(mp4a, 0);
  u16(mp4a, 0);
  u32(mp4a, static_cast<uint32_t>(std::max(1, quality.samplingRate)) << 16);
  const Bytes esds = makeEsds(quality);
  mp4a.insert(mp4a.end(), esds.begin(), esds.end());
  return box("mp4a", mp4a);
}

Bytes makeStblAudio(const SmoothStreamQuality& quality) {
  Bytes stsdPayload;
  u32(stsdPayload, 1);
  const Bytes mp4a = makeMp4a(quality);
  stsdPayload.insert(stsdPayload.end(), mp4a.begin(), mp4a.end());
  Bytes stbl = fullBox("stsd", 0, 0, stsdPayload);
  Bytes stts;
  u32(stts, 0);
  Bytes sttsBox = fullBox("stts", 0, 0, stts);
  stbl.insert(stbl.end(), sttsBox.begin(), sttsBox.end());
  Bytes stsc;
  u32(stsc, 0);
  Bytes stscBox = fullBox("stsc", 0, 0, stsc);
  stbl.insert(stbl.end(), stscBox.begin(), stscBox.end());
  Bytes stsz;
  u32(stsz, 0);
  u32(stsz, 0);
  Bytes stszBox = fullBox("stsz", 0, 0, stsz);
  stbl.insert(stbl.end(), stszBox.begin(), stszBox.end());
  Bytes stco;
  u32(stco, 0);
  Bytes stcoBox = fullBox("stco", 0, 0, stco);
  stbl.insert(stbl.end(), stcoBox.begin(), stcoBox.end());
  return box("stbl", stbl);
}

Bytes makeMinfAudio(const SmoothStreamQuality& quality) {
  Bytes smhd;
  u16(smhd, 0);
  u16(smhd, 0);
  Bytes minf = fullBox("smhd", 0, 0, smhd);
  const Bytes dinf = makeDinf();
  minf.insert(minf.end(), dinf.begin(), dinf.end());
  const Bytes stbl = makeStblAudio(quality);
  minf.insert(minf.end(), stbl.begin(), stbl.end());
  return box("minf", minf);
}

Bytes makeTrakAudio(const SmoothStreamIndex& stream, const SmoothStreamQuality& quality,
    const int64_t movieTimescale, const int64_t durationTicks) {
  const int64_t streamDuration = stream.timescale > 0 && movieTimescale > 0
      ? durationTicks * stream.timescale / movieTimescale
      : durationTicks;
  Bytes mdia = makeMdhd(stream.timescale, streamDuration);
  const Bytes hdlr = makeHdlrAudio();
  mdia.insert(mdia.end(), hdlr.begin(), hdlr.end());
  const Bytes minf = makeMinfAudio(quality);
  mdia.insert(mdia.end(), minf.begin(), minf.end());
  Bytes trak = makeTkhdAudio(durationTicks);
  const Bytes mdiaBox = box("mdia", mdia);
  trak.insert(trak.end(), mdiaBox.begin(), mdiaBox.end());
  return box("trak", trak);
}

Bytes makeFtyp() {
  Bytes ftyp;
  ftyp.insert(ftyp.end(), {'i', 's', 'o', 'm'});
  u32(ftyp, 0x200);
  ftyp.insert(ftyp.end(), {'i', 's', 'o', 'm'});
  ftyp.insert(ftyp.end(), {'i', 's', 'o', '2'});
  ftyp.insert(ftyp.end(), {'m', 'p', '4', '1'});
  return box("ftyp", ftyp);
}

} // namespace

std::vector<uint8_t> buildSmoothStreamingVideoInitSegment(const SmoothStreamIndex& stream,
    const SmoothStreamQuality& quality,
    const int64_t presentationDurationTicks,
    const int64_t presentationTimescale) {
  Bytes ftyp;
  ftyp.insert(ftyp.end(), {'i', 's', 'o', 'm'});
  u32(ftyp, 0x200);
  ftyp.insert(ftyp.end(), {'i', 's', 'o', 'm'});
  ftyp.insert(ftyp.end(), {'i', 's', 'o', '2'});
  ftyp.insert(ftyp.end(), {'a', 'v', 'c', '1'});
  ftyp.insert(ftyp.end(), {'m', 'p', '4', '1'});
  Bytes output = box("ftyp", ftyp);
  const int64_t movieTimescale = presentationTimescale > 0 ? presentationTimescale : 10'000'000;
  Bytes moov = makeMvhd(movieTimescale, presentationDurationTicks);
  const Bytes trak = makeTrak(stream, quality, movieTimescale, presentationDurationTicks);
  moov.insert(moov.end(), trak.begin(), trak.end());
  Bytes trex;
  u32(trex, 2);
  u32(trex, 1);
  u32(trex, 0);
  u32(trex, 0);
  u32(trex, 0);
  Bytes mvex = fullBox("trex", 0, 0, trex);
  moov.insert(moov.end(), mvex.begin(), mvex.end());
  const Bytes moovBox = box("moov", moov);
  output.insert(output.end(), moovBox.begin(), moovBox.end());
  return output;
}

namespace {

std::vector<uint8_t> parseUuid(const std::string& text) {
  std::vector<uint8_t> uuid;
  int high = -1;
  for (const char c : text) {
    int value = -1;
    if (c >= '0' && c <= '9') {
      value = c - '0';
    } else if (c >= 'a' && c <= 'f') {
      value = c - 'a' + 10;
    } else if (c >= 'A' && c <= 'F') {
      value = c - 'A' + 10;
    }
    if (value < 0) {
      continue;
    }
    if (high < 0) {
      high = value;
    } else {
      uuid.push_back(static_cast<uint8_t>((high << 4) | value));
      high = -1;
    }
  }
  return uuid;
}

} // namespace

std::vector<uint8_t> buildSmoothStreamingPssh(
    const std::string& systemId, const std::vector<uint8_t>& protectionData) {
  const auto uuid = parseUuid(systemId);
  if (uuid.size() != 16) {
    return {};
  }
  Bytes payload;
  payload.insert(payload.end(), uuid.begin(), uuid.end());
  u32(payload, static_cast<uint32_t>(protectionData.size()));
  payload.insert(payload.end(), protectionData.begin(), protectionData.end());
  Bytes body;
  body.push_back(0); // version
  body.insert(body.end(), {0, 0, 0});
  body.insert(body.end(), payload.begin(), payload.end());
  return box("pssh", body);
}

std::vector<uint8_t> buildSmoothStreamingAudioInitSegment(const SmoothStreamIndex& stream,
    const SmoothStreamQuality& quality,
    const int64_t presentationDurationTicks,
    const int64_t presentationTimescale) {
  Bytes output = makeFtyp();
  const int64_t movieTimescale = presentationTimescale > 0 ? presentationTimescale : 10'000'000;
  Bytes moov = makeMvhd(movieTimescale, presentationDurationTicks);
  const Bytes trak = makeTrakAudio(stream, quality, movieTimescale, presentationDurationTicks);
  moov.insert(moov.end(), trak.begin(), trak.end());
  Bytes trex;
  u32(trex, 1);
  u32(trex, 1);
  u32(trex, 0);
  u32(trex, 0);
  u32(trex, 0);
  const Bytes mvex = fullBox("trex", 0, 0, trex);
  moov.insert(moov.end(), mvex.begin(), mvex.end());
  const Bytes moovBox = box("moov", moov);
  output.insert(output.end(), moovBox.begin(), moovBox.end());
  return output;
}

} // namespace coral
