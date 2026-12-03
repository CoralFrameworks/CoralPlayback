#include <coral/source/hls/HlsContentSteering.h>
#include <coral/source/hls/HlsContentSteeringClient.h>

#include "source/hls/HlsChunkSource.h"
#include "source/hls/HlsChunkCoreMediaSource.h"
#include "source/hls/HlsPlaylistTracker.h"
#include <coral/source/hls/HlsTimestampAdjusterProvider.h>
#include "source/hls/HlsVariantGrouping.h"
#include <coral/source/MediaItem.h>
#include <coral/datasource/DataSource.h>
#include <coral/media/CryptoDecryptor.h>

#include <coral/media/CryptoInfo.h>

#include <gtest/gtest.h>

namespace coral {
namespace {

TEST(HlsPlaylistTest, ParsesMediaPlaylist) {
  const std::string playlist =
      "#EXTM3U\n"
      "#EXT-X-VERSION:3\n"
      "#EXT-X-TARGETDURATION:2\n"
      "#EXTINF:1.5,\n"
      "seg-1.ts\n"
      "#EXTINF:2.0,\n"
      "seg-2.ts\n"
      "#EXT-X-ENDLIST\n";
  const HlsPlaylist parsed = HlsPlaylistParser::parse("https://example.test/live/index.m3u8", playlist);
  EXPECT_FALSE(parsed.master);
  EXPECT_TRUE(parsed.endList);
  ASSERT_EQ(parsed.segments.size(), 2U);
  EXPECT_EQ(parsed.segments[0].uri, "https://example.test/live/seg-1.ts");
  EXPECT_EQ(parsed.segments[1].uri, "https://example.test/live/seg-2.ts");
  EXPECT_EQ(parsed.segments[0].durationUs, 1'500'000);
  EXPECT_EQ(parsed.getDurationUs(), 3'500'000);
}

TEST(HlsPlaylistTest, ParsesDateRangeVersionAndIFramesOnly) {
  const std::string playlist =
      "#EXTM3U\n#EXT-X-VERSION:7\n#EXT-X-I-FRAMES-ONLY\n#EXT-X-TARGETDURATION:2\n"
      "#EXT-X-DATERANGE:ID=\"ad-1\",CLASS=\"com.example.ad\",START-DATE=\"2026-01-01T00:00:00Z\","
      "DURATION=12.5,PLANNED-DURATION=15,X-CLIENT-ATTRIBUTE=\"v\"\n"
      "#EXTINF:1.0,\nseg.m4s\n#EXT-X-ENDLIST\n";
  const auto parsed = HlsPlaylistParser::parse("https://cdn.test/live.m3u8", playlist);
  EXPECT_EQ(parsed.version, 7);
  EXPECT_TRUE(parsed.iFramesOnly);
  ASSERT_EQ(parsed.dateRanges.size(), 1U);
  EXPECT_EQ(parsed.dateRanges[0].id, "ad-1");
  EXPECT_EQ(parsed.dateRanges[0].className, "com.example.ad");
  EXPECT_EQ(parsed.dateRanges[0].durationUs, 12'500'000);
  EXPECT_EQ(parsed.dateRanges[0].plannedDurationUs, 15'000'000);
  EXPECT_EQ(parsed.dateRanges[0].xClientAttribute, "v");
}

TEST(HlsPlaylistTest, RecordsImportedDefineNames) {
  const std::string master =
      "#EXTM3U\n#EXT-X-DEFINE:NAME=\"host\",VALUE=\"cdn.example\"\n"
      "#EXT-X-STREAM-INF:BANDWIDTH=1000\nv.m3u8\n";
  const auto parsedMaster = HlsPlaylistParser::parse("https://origin.test/master.m3u8", master);
  ASSERT_EQ(parsedMaster.variables.count("host"), 1U);
  EXPECT_TRUE(parsedMaster.importedVariables.empty());

  const std::string media =
      "#EXTM3U\n#EXT-X-DEFINE:IMPORT=\"host\"\n#EXTINF:1.0,\n{$host}/seg.m4s\n#EXT-X-ENDLIST\n";
  const auto parsedMedia = HlsPlaylistParser::parse("https://origin.test/v.m3u8", media,
      parsedMaster.variables);
  ASSERT_EQ(parsedMedia.importedVariables.size(), 1U);
  EXPECT_EQ(parsedMedia.importedVariables[0], "host");
  ASSERT_EQ(parsedMedia.segments.size(), 1U);
  EXPECT_EQ(parsedMedia.segments[0].uri, "https://origin.test/cdn.example/seg.m4s");
}

TEST(HlsPlaylistTest, ParsesScte35DateRangeAttributes) {
  const std::string playlist =
      "#EXTM3U\n#EXT-X-TARGETDURATION:2\n"
      "#EXT-X-DATERANGE:ID=\"14848209-1796039360\","
      "START-DATE=\"2026-11-30T11:49:20.640000Z\",PLANNED-DURATION=38.4,"
      "SCTE35-OUT=0xFC302000000000000000FFF00F0500E290D17FFFFE0034BC00C00000000000E4612424\n"
      "#EXTINF:1.92,\nseg.ts\n#EXT-X-ENDLIST\n";
  const auto parsed = HlsPlaylistParser::parse("https://cdn.test/live.m3u8", playlist);
  ASSERT_EQ(parsed.dateRanges.size(), 1U);
  EXPECT_EQ(parsed.dateRanges[0].id, "14848209-1796039360");
  ASSERT_EQ(parsed.dateRanges[0].attributes.count("SCTE35-OUT"), 1U);
  EXPECT_EQ(parsed.dateRanges[0].attributes.at("SCTE35-OUT"),
      "0xFC302000000000000000FFF00F0500E290D17FFFFE0034BC00C00000000000E4612424");
  EXPECT_EQ(parsed.segments.size(), 1U);
}

TEST(HlsPlaylistTest, ParsesMultivariantPlaylistAndResolvesUris) {
  const std::string playlist =
      "#EXTM3U\n"
      "#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS=\"avc1.4d401e,mp4a.40.2\"\n"
      "low/index.m3u8\n"
      "#EXT-X-STREAM-INF:BANDWIDTH=2400000,RESOLUTION=1280x720\n"
      "/high/index.m3u8\n";
  const HlsPlaylist parsed =
      HlsPlaylistParser::parse("https://example.test/media/master.m3u8", playlist);
  ASSERT_TRUE(parsed.master);
  ASSERT_EQ(parsed.variants.size(), 2U);
  EXPECT_EQ(parsed.variants[0].bandwidth, 800000);
  EXPECT_EQ(parsed.variants[0].uri, "https://example.test/media/low/index.m3u8");
  EXPECT_EQ(parsed.variants[0].width, 640);
  EXPECT_EQ(parsed.variants[1].uri, "https://example.test/high/index.m3u8");
}

TEST(HlsPlaylistTest, ParsesRenditionsAndGroups) {
  const std::string playlist =
      "#EXTM3U\n"
      "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"aud\",NAME=\"English\",LANGUAGE=\"en\",DEFAULT=YES,URI=\"audio.m3u8\"\n"
      "#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID=\"subs\",NAME=\"English\",LANGUAGE=\"en\",URI=\"subs.m3u8\"\n"
      "#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,AUDIO=\"aud\",SUBTITLES=\"subs\"\n"
      "video.m3u8\n";
  const HlsPlaylist parsed =
      HlsPlaylistParser::parse("https://example.test/master.m3u8", playlist);
  ASSERT_TRUE(parsed.master);
  ASSERT_EQ(parsed.renditions.size(), 2U);
  EXPECT_EQ(parsed.renditions[0].type, "AUDIO");
  EXPECT_EQ(parsed.renditions[0].groupId, "aud");
  EXPECT_TRUE(parsed.renditions[0].isDefault);
  EXPECT_EQ(parsed.renditions[0].uri, "https://example.test/audio.m3u8");
  EXPECT_EQ(parsed.renditions[1].type, "SUBTITLES");
  ASSERT_EQ(parsed.variants.size(), 1U);
  EXPECT_EQ(parsed.variants[0].audioGroupId, "aud");
  EXPECT_EQ(parsed.variants[0].subtitleGroupId, "subs");
}
TEST(HlsPlaylistTest, DecryptsAes128CbcTestVector) {
  const std::vector<uint8_t> key = {
      0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6,
      0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c};
  const std::vector<uint8_t> iv = {
      0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
  const std::vector<uint8_t> ciphertext = {
      0x76, 0x49, 0xab, 0xac, 0x81, 0x19, 0xb2, 0x46,
      0xce, 0xe9, 0x8e, 0x9b, 0x12, 0xe9, 0x19, 0x7d};
  const std::vector<uint8_t> plaintext =
      Aes128CbcDecryptor::decrypt(key, iv, ciphertext);
  ASSERT_EQ(plaintext.size(), 16U);
  EXPECT_EQ(plaintext[0], 0x6b);
  EXPECT_EQ(plaintext[1], 0xc1);
  EXPECT_EQ(plaintext[15], 0x2a);
}
TEST(HlsPlaylistTest, DecryptsAes128CtrTestVector) {
  const std::vector<uint8_t> key = {
      0x2b, 0x7e, 0x15, 0x16, 0x28, 0xae, 0xd2, 0xa6,
      0xab, 0xf7, 0x15, 0x88, 0x09, 0xcf, 0x4f, 0x3c};
  const std::vector<uint8_t> iv = {
      0xf0, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7,
      0xf8, 0xf9, 0xfa, 0xfb, 0xfc, 0xfd, 0xfe, 0xff};
  std::vector<uint8_t> data = {
      0x87, 0x4d, 0x61, 0x91, 0xb6, 0x20, 0xe3, 0x26,
      0x1b, 0xef, 0x68, 0x64, 0x99, 0x0d, 0xb6, 0xce};
  Aes128CbcDecryptor::ctrDecrypt(key, iv, data.data(), data.size());
  EXPECT_EQ(data[0], 0x6b);
  EXPECT_EQ(data[1], 0xc1);
  EXPECT_EQ(data[15], 0x2a);
}
TEST(HlsPlaylistTest, StoresCencSubsampleSizes) {
  CryptoInfo info;
  info.setMode(CryptoMode::CRYPTO_MODE_AES_CTR);
  info.setSubsampleCount(2);
  info.setClearDataSize(0, 16);
  info.setEncryptedDataSize(0, 32);
  info.setClearDataSize(1, 8);
  info.setEncryptedDataSize(1, 24);
  ASSERT_EQ(info.subsampleCount(), 2U);
  EXPECT_EQ(info.clearDataSizes()[0], 16);
  EXPECT_EQ(info.encryptedDataSizes()[1], 24);
}
TEST(HlsPlaylistTest, DecryptsCencSubsampleRanges) {
  const std::vector<uint8_t> key(16, 0x11);
  const std::vector<uint8_t> iv(16, 0);
  std::vector<uint8_t> data(64);
  for (size_t i = 0; i < data.size(); ++i) {
    data[i] = static_cast<uint8_t>(i);
  }
  const std::vector<uint8_t> original = data;
  const std::vector<int> clear = {16, 8};
  const std::vector<int> encrypted = {32, 8};
  Aes128CbcDecryptor::ctrDecryptSubsamples(key, iv, data.data(), data.size(), clear, encrypted);
  EXPECT_EQ(data[0], original[0]);
  EXPECT_NE(data[16], original[16]);
  Aes128CbcDecryptor::ctrDecryptSubsamples(key, iv, data.data(), data.size(), clear, encrypted);
  EXPECT_EQ(data, original);
}
TEST(HlsPlaylistTest, IncreasesClearDataOfFirstSubsample) {
  CryptoInfo info;
  info.setMode(CryptoMode::CRYPTO_MODE_AES_CTR);
  info.setSubsampleCount(2);
  info.setClearDataSize(0, 10);
  info.setEncryptedDataSize(0, 20);
  info.setClearDataSize(1, 7);
  info.setEncryptedDataSize(1, 9);
  info.increaseClearDataFirstSubSampleBy(6);
  EXPECT_EQ(info.clearDataSizes()[0], 16);
  EXPECT_EQ(info.encryptedDataSizes()[0], 20);
  EXPECT_EQ(info.clearDataSizes()[1], 7);
  EXPECT_EQ(info.encryptedDataSizes()[1], 9);
}

TEST(HlsPlaylistTest, ParsesByteRangeSegments) {
  const std::string playlist =
      "#EXTM3U\n"
      "#EXTINF:2.0,\n"
      "#EXT-X-BYTERANGE:100@20\n"
      "seg.ts\n"
      "#EXTINF:2.0,\n"
      "#EXT-X-BYTERANGE:50\n"
      "seg.ts\n";
  const HlsPlaylist parsed = HlsPlaylistParser::parse("https://example.test/index.m3u8", playlist);
  ASSERT_EQ(parsed.segments.size(), 2U);
  EXPECT_EQ(parsed.segments[0].rangeStart, 20);
  EXPECT_EQ(parsed.segments[0].rangeLength, 100);
  EXPECT_EQ(parsed.segments[1].rangeStart, 120);
  EXPECT_EQ(parsed.segments[1].rangeLength, 50);
}

TEST(HlsPlaylistTest, ParsesMapByteRange) {
  const std::string playlist =
      "#EXTM3U\n"
      "#EXT-X-MAP:URI=\"init.mp4\",BYTERANGE=\"100@20\"\n"
      "#EXTINF:2.0,\n"
      "seg.m4s\n";
  const HlsPlaylist parsed = HlsPlaylistParser::parse("https://example.test/index.m3u8", playlist);
  EXPECT_EQ(parsed.initializationUri, "https://example.test/init.mp4");
  EXPECT_EQ(parsed.initializationRangeStart, 20);
  EXPECT_EQ(parsed.initializationRangeLength, 100);
}

TEST(HlsPlaylistTest, KeepsPerSegmentDrmInitDataForKeyRotation) {
  const std::string playlist =
      "#EXTM3U\n"
      "#EXT-X-KEY:METHOD=SAMPLE-AES,URI=\"key-1\"\n"
      "#EXTINF:2.0,\n"
      "a.m4s\n"
      "#EXT-X-KEY:METHOD=SAMPLE-AES,URI=\"key-2\"\n"
      "#EXTINF:2.0,\n"
      "b.m4s\n";
  const HlsPlaylist parsed = HlsPlaylistParser::parse(
      "https://example.test/index.m3u8", playlist);
  ASSERT_EQ(parsed.segments.size(), 2U);
  ASSERT_EQ(parsed.segments[0].drmInitData.size(), 1U);
  ASSERT_EQ(parsed.segments[1].drmInitData.size(), 1U);
  const auto& firstData = parsed.segments[0].drmInitData.get(0).data;
  const auto& secondData = parsed.segments[1].drmInitData.get(0).data;
  EXPECT_EQ(std::string(firstData.begin(), firstData.end()), "https://example.test/key-1");
  EXPECT_EQ(std::string(secondData.begin(), secondData.end()), "https://example.test/key-2");
}
TEST(HlsPlaylistTest, MapsPlayReadyHlsKeyFormat) {
  const std::string playlist =
      "#EXTM3U\n"
      "#EXT-X-KEY:METHOD=SAMPLE-AES,KEYFORMAT=\"com.microsoft.playready\","
      "URI=\"skd://key\"\n"
      "#EXTINF:2.0,\n"
      "a.m4s\n";
  const HlsPlaylist parsed = HlsPlaylistParser::parse(
      "https://example.test/index.m3u8", playlist);
  ASSERT_EQ(parsed.segments.size(), 1U);
  ASSERT_EQ(parsed.segments[0].drmInitData.size(), 1U);
  EXPECT_EQ(parsed.segments[0].drmInitData.get(0).type,
      "urn:uuid:9a04f079-9840-4286-ab92-e65be0885f95");
}

TEST(HlsPlaylistTest, ParsesLowLatencyServerControl) {
  const std::string playlist =
      "#EXTM3U\n"
      "#EXT-X-SERVER-CONTROL:CAN-BLOCK-RELOAD=YES,CAN-SKIP-UNTIL=12.0,HOLD-BACK=6.0,PART-HOLD-BACK=1.5\n"
      "#EXT-X-PART-INF:PART-TARGET=0.5\n"
      "#EXT-X-TARGETDURATION:2\n"
      "#EXTINF:2.0,\n"
      "a.ts\n";
  const HlsPlaylist parsed = HlsPlaylistParser::parse(
      "https://example.test/index.m3u8", playlist);
  EXPECT_TRUE(parsed.canBlockReload);
  EXPECT_EQ(parsed.canSkipUntilUs, 12000000);
  EXPECT_EQ(parsed.holdBackUs, 6000000);
  EXPECT_EQ(parsed.partHoldBackUs, 1500000);
  EXPECT_EQ(parsed.partTargetDurationUs, 500000);
}
TEST(HlsPlaylistTest, ParsesLowLatencyPartsAndPreloadHint) {
  const std::string playlist =
      "#EXTM3U\n"
      "#EXT-X-PART-INF:PART-TARGET=0.5\n"
      "#EXT-X-PART:DURATION=0.5,URI=\"part0.m4s\",INDEPENDENT=YES\n"
      "#EXT-X-PART:DURATION=0.5,URI=\"gap.m4s\",GAP=YES\n"
      "#EXTINF:1.0,\n"
      "seg.m4s\n"
      "#EXT-X-PRELOAD-HINT:TYPE=PART,URI=\"part1.m4s\",BYTERANGE-START=0,BYTERANGE-LENGTH=100\n";
  const HlsPlaylist parsed = HlsPlaylistParser::parse(
      "https://example.test/index.m3u8", playlist);
  ASSERT_EQ(parsed.segments.size(), 1U);
  ASSERT_EQ(parsed.segments[0].parts.size(), 2U);
  EXPECT_EQ(parsed.segments[0].parts[0].uri, "https://example.test/part0.m4s");
  EXPECT_EQ(parsed.segments[0].parts[0].durationUs, 500000);
  EXPECT_TRUE(parsed.segments[0].parts[0].independent);
  EXPECT_EQ(parsed.segments[0].parts[1].uri, "https://example.test/gap.m4s");
  EXPECT_TRUE(parsed.segments[0].parts[1].gap);
  EXPECT_EQ(parsed.preloadHint.type, "PART");
  EXPECT_EQ(parsed.preloadHint.uri, "https://example.test/part1.m4s");
  EXPECT_EQ(parsed.preloadHint.rangeLength, 100);
}
TEST(HlsPlaylistTest, KeepsTrailingLowLatencyParts) {
  const std::string playlist =
      "#EXTM3U\n"
      "#EXT-X-PART-INF:PART-TARGET=0.5\n"
      "#EXT-X-PART:DURATION=0.5,URI=\"trailing.m4s\",INDEPENDENT=YES\n"
      "#EXT-X-PRELOAD-HINT:TYPE=PART,URI=\"next.m4s\"\n";
  const HlsPlaylist parsed = HlsPlaylistParser::parse(
      "https://example.test/index.m3u8", playlist);
  ASSERT_EQ(parsed.trailingParts.size(), 2U);
  ASSERT_EQ(parsed.segments.size(), 1U);
  EXPECT_EQ(parsed.segments[0].parts.size(), 1U);
  EXPECT_EQ(parsed.trailingParts[0].uri, "https://example.test/trailing.m4s");
  EXPECT_TRUE(parsed.trailingParts[1].isPreload);
  EXPECT_EQ(parsed.trailingParts[1].uri, "https://example.test/next.m4s");
}
TEST(HlsPlaylistTest, BuildsTheBlockingReloadQuery) {
  EXPECT_EQ(HlsPlaylistTracker::buildBlockingUrl(
                "https://example.test/live.m3u8?token=x", 12, 3),
      "https://example.test/live.m3u8?token=x&_HLS_msn=12&_HLS_part=3");
  EXPECT_EQ(HlsPlaylistTracker::buildBlockingUrl(
                "https://example.test/live.m3u8", 12, 0),
      "https://example.test/live.m3u8?_HLS_msn=12&_HLS_part=0");
  EXPECT_EQ(HlsPlaylistTracker::buildBlockingUrl(
                "https://example.test/live.m3u8", 12, 3, true, "v2"),
      "https://example.test/live.m3u8?_HLS_msn=12&_HLS_part=3&_HLS_skip=v2");
}
TEST(HlsPlaylistTest, ParsesProgramDateTime) {
  const std::string playlist =
      "#EXTM3U\n"
      "#EXT-X-PROGRAM-DATE-TIME:2024-01-01T00:00:00Z\n"
      "#EXTINF:2.0,\n"
      "a.ts\n";
  const HlsPlaylist parsed = HlsPlaylistParser::parse("https://example.test/index.m3u8", playlist);
  ASSERT_EQ(parsed.segments.size(), 1U);
  EXPECT_EQ(parsed.segments[0].programDateTimeMs, 1704067200000LL);
}

TEST(HlsPlaylistTest, ParsesMediaSequenceAndDiscontinuity) {
  const std::string playlist =
      "#EXTM3U\n"
      "#EXT-X-MEDIA-SEQUENCE:42\n"
      "#EXT-X-DISCONTINUITY-SEQUENCE:3\n"
      "#EXTINF:2.0,\n"
      "a.ts\n"
      "#EXT-X-DISCONTINUITY\n"
      "#EXTINF:2.0,\n"
      "b.ts\n";
  const HlsPlaylist parsed = HlsPlaylistParser::parse("https://example.test/index.m3u8", playlist);
  EXPECT_EQ(parsed.mediaSequence, 42);
  EXPECT_EQ(parsed.discontinuitySequence, 3);
  ASSERT_EQ(parsed.segments.size(), 2U);
  EXPECT_EQ(parsed.segments[0].sequence, 42);
  EXPECT_EQ(parsed.segments[1].sequence, 43);
  EXPECT_FALSE(parsed.segments[0].discontinuity);
  EXPECT_TRUE(parsed.segments[1].discontinuity);
}

TEST(HlsPlaylistTest, ResolvesWindowsStyleRelativeUris) {
  EXPECT_EQ(HlsPlaylistParser::resolveUrl("C:\\media\\index.m3u8", "seg.ts"),
            "C:\\media\\seg.ts");
}

TEST(HlsPlaylistTest, MarksEncryptedPlaylists) {
  const std::string playlist =
      "#EXTM3U\n"
      "#EXT-X-KEY:METHOD=AES-128,URI=\"key.bin\"\n"
      "#EXTINF:1.0,\n"
      "seg.ts\n";
  const HlsPlaylist parsed = HlsPlaylistParser::parse("https://example.test/index.m3u8", playlist);
  EXPECT_TRUE(parsed.encrypted);
  EXPECT_TRUE(parsed.drmInitData.isEmpty());
}

TEST(HlsPlaylistTest, ParsesSessionKeyAndGap) {
  const std::string playlist =
      "#EXTM3U\n"
      "#EXT-X-SESSION-KEY:METHOD=AES-128,URI=\"session.key\"\n"
      "#EXTINF:1.0,\n"
      "seg-1.ts\n"
      "#EXT-X-GAP\n"
      "#EXTINF:1.0,\n"
      "seg-2.ts\n";
  const HlsPlaylist parsed = HlsPlaylistParser::parse("https://example.test/index.m3u8", playlist);
  ASSERT_EQ(parsed.sessionKeys.size(), 1U);
  EXPECT_EQ(parsed.sessionKeys[0].method, "AES-128");
  EXPECT_EQ(parsed.sessionKeys[0].uri, "https://example.test/session.key");
  ASSERT_EQ(parsed.segments.size(), 2U);
  EXPECT_FALSE(parsed.segments[0].gap);
  EXPECT_TRUE(parsed.segments[1].gap);
}

TEST(HlsPlaylistTest, ExpandsDefineVariablesAndParsesStartOffset) {
  const std::string playlist =
      "#EXTM3U\n"
      "#EXT-X-DEFINE:NAME=\"path\",VALUE=\"segments\"\n"
      "#EXT-X-START:TIME-OFFSET=-10.5,PRECISE=YES\n"
      "#EXT-X-TARGETDURATION:2\n"
      "#EXTINF:1.0,\n"
      "{$path}/seg-1.ts\n"
      "#EXT-X-ENDLIST\n";
  const HlsPlaylist parsed = HlsPlaylistParser::parse("https://example.test/live/index.m3u8", playlist);
  ASSERT_EQ(parsed.variables.count("path"), 1U);
  EXPECT_EQ(parsed.variables.at("path"), "segments");
  EXPECT_EQ(parsed.startOffsetUs, -10'500'000);
  EXPECT_TRUE(parsed.startPrecise);
  ASSERT_EQ(parsed.segments.size(), 1U);
  EXPECT_EQ(parsed.segments[0].uri, "https://example.test/live/segments/seg-1.ts");
}

TEST(HlsPlaylistTest, ExpandsDefineQueryParameter) {
  const std::string playlist =
      "#EXTM3U\n"
      "#EXT-X-DEFINE:QUERYPARAM=\"token\"\n"
      "#EXT-X-TARGETDURATION:2\n"
      "#EXTINF:1.0,\n"
      "{$token}/seg-1.ts\n"
      "#EXT-X-ENDLIST\n";
  const HlsPlaylist parsed = HlsPlaylistParser::parse(
      "https://example.test/live/index.m3u8?token=abc123", playlist);
  ASSERT_EQ(parsed.variables.count("token"), 1U);
  EXPECT_EQ(parsed.variables.at("token"), "abc123");
  ASSERT_EQ(parsed.segments.size(), 1U);
  EXPECT_EQ(parsed.segments[0].uri, "https://example.test/live/abc123/seg-1.ts");
}

TEST(HlsPlaylistTest, ParsesIFrameVariants) {
  const std::string playlist =
      "#EXTM3U\n"
      "#EXT-X-I-FRAME-STREAM-INF:BANDWIDTH=120000,RESOLUTION=640x360,"
      "CODECS=\"avc1.4d401e\",URI=\"iframe/index.m3u8\"\n";
  const HlsPlaylist parsed =
      HlsPlaylistParser::parse("https://example.test/master.m3u8", playlist);
  ASSERT_EQ(parsed.iFrameVariants.size(), 1U);
  EXPECT_EQ(parsed.iFrameVariants[0].uri, "https://example.test/iframe/index.m3u8");
  EXPECT_EQ(parsed.iFrameVariants[0].bandwidth, 120000);
  EXPECT_EQ(parsed.iFrameVariants[0].width, 640);
  EXPECT_EQ(parsed.iFrameVariants[0].height, 360);
  EXPECT_EQ(parsed.iFrameVariants[0].codecs, "avc1.4d401e");
}

TEST(HlsPlaylistTest, ParsesSessionDataAndIndependentSegments) {
  const std::string playlist =
      "#EXTM3U\n"
      "#EXT-X-INDEPENDENT-SEGMENTS\n"
      "#EXT-X-SESSION-DATA:DATA-ID=\"com.example.title\",VALUE=\"Live\",LANGUAGE=\"en\"\n"
      "#EXT-X-SESSION-DATA:DATA-ID=\"com.example.poster\",URI=\"poster.jpg\"\n";
  const HlsPlaylist parsed =
      HlsPlaylistParser::parse("https://example.test/master.m3u8", playlist);
  EXPECT_TRUE(parsed.independentSegments);
  ASSERT_EQ(parsed.sessionData.size(), 2U);
  EXPECT_EQ(parsed.sessionData[0].dataId, "com.example.title");
  EXPECT_EQ(parsed.sessionData[0].value, "Live");
  EXPECT_EQ(parsed.sessionData[0].language, "en");
  EXPECT_EQ(parsed.sessionData[1].uri, "https://example.test/poster.jpg");
}

TEST(HlsPlaylistTest, ImportsVariablesFromTheMasterPlaylist) {
  const std::string playlist =
      "#EXTM3U\n"
      "#EXT-X-DEFINE:IMPORT=\"path\"\n"
      "#EXT-X-TARGETDURATION:2\n"
      "#EXTINF:1.0,\n"
      "{$path}/seg-1.ts\n"
      "#EXT-X-ENDLIST\n";
  const HlsPlaylist parsed = HlsPlaylistParser::parse(
      "https://example.test/live/index.m3u8", playlist, {{"path", "segments"}});
  ASSERT_EQ(parsed.segments.size(), 1U);
  EXPECT_EQ(parsed.segments[0].uri, "https://example.test/live/segments/seg-1.ts");
}

TEST(HlsPlaylistTest, ParsesSkipAndRenditionReports) {
  const std::string playlist =
      "#EXTM3U\n"
      "#EXT-X-SKIP:SKIPPED-SEGMENTS=42\n"
      "#EXT-X-RENDITION-REPORT:URI=\"../low/index.m3u8\",LAST-MSN=99,LAST-PART=3\n";
  const HlsPlaylist parsed =
      HlsPlaylistParser::parse("https://example.test/high/index.m3u8", playlist);
  EXPECT_EQ(parsed.skippedSegments, 42);
  ASSERT_EQ(parsed.renditionReports.size(), 1U);
  EXPECT_EQ(parsed.renditionReports[0].uri, "https://example.test/low/index.m3u8");
  EXPECT_EQ(parsed.renditionReports[0].lastMediaSequence, 99);
  EXPECT_EQ(parsed.renditionReports[0].lastPart, 3);
}

TEST(HlsPlaylistTest, ParsesContentSteering) {
  const std::string playlist =
      "#EXTM3U\n"
      "#EXT-X-CONTENT-STEERING:SERVER-URI=\"/steering?token=x\",PATHWAY-ID=\"cdn-a\"\n"
      "#EXT-X-STREAM-INF:BANDWIDTH=800000\n"
      "low.m3u8\n";
  const HlsPlaylist parsed =
      HlsPlaylistParser::parse("https://example.test/master.m3u8", playlist);
  EXPECT_TRUE(parsed.hasContentSteering);
  EXPECT_EQ(parsed.contentSteering.serverUri, "https://example.test/steering?token=x");
  EXPECT_EQ(parsed.contentSteering.pathwayId, "cdn-a");
}

TEST(HlsPlaylistTest, ParsesContentSteeringPriority) {
  const std::string json =
      "{\"VERSION\":1,\"TTL\":300,\"PATHWAY-PRIORITY\":[\"cdn-b\",\"cdn-a\"]}";
  const auto manifest = HlsContentSteeringParser::parse(json);
  ASSERT_TRUE(manifest.has_value());
  EXPECT_EQ(manifest->version, 1);
  EXPECT_EQ(manifest->ttlSeconds, 300);
  ASSERT_EQ(manifest->pathwayPriority.size(), 2U);
  EXPECT_EQ(manifest->pathwayPriority[0], "cdn-b");
  EXPECT_EQ(manifest->pathwayPriority[1], "cdn-a");
}

TEST(HlsPlaylistTest, FetchesContentSteeringWithPathwayId) {
  const std::string json =
      "{\"VERSION\":1,\"TTL\":60,\"PATHWAY-PRIORITY\":[\"cdn-b\"]}";
  std::string requested;
  int requests = 0;
  AVDataSourceFactory factory = [json, &requested, &requests](const std::string& uri) {
    requested = uri;
    ++requests;
    return std::make_shared<AVByteArrayDataSource>(
        std::vector<uint8_t>(json.begin(), json.end()));
  };
  HlsContentSteeringClient client(factory);
  const auto manifest = client.fetch("https://example.test/steering", "cdn-a");
  ASSERT_TRUE(manifest.has_value());
  EXPECT_EQ(requested, "https://example.test/steering?PATHWAY-ID=cdn-a");
  ASSERT_EQ(manifest->pathwayPriority.size(), 1U);
  EXPECT_EQ(manifest->pathwayPriority[0], "cdn-b");
  const auto cached = client.fetch("https://example.test/steering", "cdn-a");
  EXPECT_TRUE(cached.has_value());
  EXPECT_EQ(requests, 1);
}

TEST(HlsPlaylistTest, ParsesVariantPathwayId) {
  const std::string playlist =
      "#EXTM3U\n"
      "#EXT-X-STREAM-INF:BANDWIDTH=800000,PATHWAY-ID=\"cdn-a\"\n"
      "low.m3u8\n";
  const HlsPlaylist parsed =
      HlsPlaylistParser::parse("https://example.test/master.m3u8", playlist);
  ASSERT_EQ(parsed.variants.size(), 1U);
  EXPECT_EQ(parsed.variants[0].pathwayId, "cdn-a");
}

TEST(HlsPlaylistTest, TracksInitializationMapsPerSegment) {
  const std::string playlist =
      "#EXTM3U\n"
      "#EXT-X-MAP:URI=\"init1.mp4\"\n"
      "#EXTINF:2.0,\n"
      "seg1.m4s\n"
      "#EXT-X-MAP:URI=\"init2.mp4\"\n"
      "#EXTINF:2.0,\n"
      "seg2.m4s\n";
  const HlsPlaylist parsed =
      HlsPlaylistParser::parse("https://example.test/index.m3u8", playlist);
  ASSERT_EQ(parsed.segments.size(), 2U);
  EXPECT_EQ(parsed.segments[0].initializationUri, "https://example.test/init1.mp4");
  EXPECT_EQ(parsed.segments[1].initializationUri, "https://example.test/init2.mp4");
}

TEST(HlsPlaylistTest, PlaylistTrackerFallsBackToRedundantUrl) {
  const std::string media =
      "#EXTM3U\n#EXT-X-TARGETDURATION:2\n#EXTINF:2.0,\nseg.ts\n#EXT-X-ENDLIST\n";
  auto factory = [media](const std::string& url) {
    if (url.find("primary") != std::string::npos) {
      return std::make_shared<AVByteArrayDataSource>(std::vector<uint8_t>{});
    }
    return std::make_shared<AVByteArrayDataSource>(
        std::vector<uint8_t>(media.begin(), media.end()));
  };
  HlsPlaylistTracker tracker("https://cdn.test/primary.m3u8",
      {"https://cdn.test/backup.m3u8"}, factory);
  const HlsPlaylist playlist = tracker.load();
  ASSERT_EQ(playlist.segments.size(), 1U);
  EXPECT_EQ(tracker.getActiveUrl(), "https://cdn.test/backup.m3u8");
  EXPECT_TRUE(tracker.hasPlaylist());
  EXPECT_FALSE(tracker.isStale());
  EXPECT_EQ(tracker.getLastPlaylist().segments.size(), 1U);
}

TEST(HlsPlaylistTest, MergesContentSteeringPathwayVariants) {
  SegmentVariant first;
  first.mediaType = MediaType::kMediaTypeVideo;
  first.bandwidth = 1'000'000;
  first.width = 1280;
  first.height = 720;
  first.codecs = "avc1.4d401f";
  first.language = "en";
  first.pathwayId = "cdns";
  first.playlistUrl = "https://a.test/v.m3u8";
  SegmentVariant second = first;
  second.pathwayId = "cdnb";
  second.playlistUrl = "https://b.test/v.m3u8";
  SegmentVariant independent = first;
  independent.pathwayId.clear();
  independent.playlistUrl = "https://c.test/v.m3u8";

  const auto merged = mergeContentSteeringPathways(
      {first, second, independent});
  ASSERT_EQ(merged.size(), 2U);
  ASSERT_EQ(merged[0].redundantPlaylistUrls.size(), 1U);
  EXPECT_EQ(merged[0].redundantPlaylistUrls[0], "https://b.test/v.m3u8");
  EXPECT_TRUE(merged[1].redundantPlaylistUrls.empty());
}

TEST(HlsPlaylistTest, TimestampAdjusterProviderSharesPerDiscontinuity) {
  HlsTimestampAdjusterProvider provider;
  auto first = provider.getAdjuster(0);
  auto same = provider.getAdjuster(0);
  auto next = provider.getAdjuster(1);
  EXPECT_EQ(first, same);
  EXPECT_NE(first, next);
  EXPECT_EQ(provider.size(), 2U);
  EXPECT_EQ(first->adjustSampleTimestamp(5'000'000), 0);
  EXPECT_EQ(first->adjustSampleTimestamp(6'000'000), 1'000'000);
  provider.reset();
  EXPECT_EQ(provider.size(), 0U);
}

TEST(HlsPlaylistTest, TracksDiscontinuitySequencePerSegment) {
  const std::string playlist =
      "#EXTM3U\n#EXT-X-DISCONTINUITY-SEQUENCE:2\n#EXT-X-TARGETDURATION:2\n"
      "#EXTINF:2.0,\na.ts\n#EXT-X-DISCONTINUITY\n#EXTINF:2.0,\nb.ts\n#EXT-X-ENDLIST\n";
  const auto parsed = HlsPlaylistParser::parse("https://cdn.test/live.m3u8", playlist);
  ASSERT_EQ(parsed.segments.size(), 2U);
  EXPECT_EQ(parsed.segments[0].discontinuitySequence, 2);
  EXPECT_EQ(parsed.segments[1].discontinuitySequence, 3);
  EXPECT_TRUE(parsed.segments[1].discontinuity);
}

TEST(HlsPlaylistTest, SwitchesChunkPathwayByPriority) {
  HlsChunkVariant first;
  first.mediaType = MediaType::kMediaTypeVideo;
  first.pathwayId = "cdn-a";
  first.playlistUrl = "https://a.test/v.m3u8";
  HlsChunkVariant second = first;
  second.pathwayId = "cdn-b";
  second.playlistUrl = "https://b.test/v.m3u8";
  HlsChunkGroup group;
  group.mediaType = MediaType::kMediaTypeVideo;
  group.variants = {first, second};
  auto factory = [](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(std::vector<uint8_t>{});
  };
  auto source = std::make_shared<HlsChunkCoreMediaSource>(
      MediaItem::fromUrl("https://origin.test/master.m3u8"),
      std::vector<HlsChunkGroup>{group}, factory, false, 0, true);
  EXPECT_EQ(source->getActivePathway(), "cdn-a");
  EXPECT_TRUE(source->setPathwayPriority({"cdn-b"}));
  EXPECT_EQ(source->getActivePathway(), "cdn-b");
}

TEST(HlsPlaylistTest, ParsesExtendedVariantAndRenditionAttributes) {
  const std::string playlist =
      "#EXTM3U\n"
      "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"aud\",NAME=\"English\",LANGUAGE=\"en\","
      "DEFAULT=YES,AUTOSELECT=YES,CHANNELS=\"2\",CHARACTERISTICS=\"public.accessibility\","
      "INSTREAM-ID=\"CC1\",URI=\"audio.m3u8\"\n"
      "#EXT-X-STREAM-INF:BANDWIDTH=1000000,AVERAGE-BANDWIDTH=900000,"
      "RESOLUTION=1280x720,FRAME-RATE=29.97,VIDEO-RANGE=PQ,HDCP-LEVEL=TYPE-0,"
      "SCORE=1.5,CLOSED-CAPTIONS=NONE,AUDIO=\"aud\",CODECS=\"avc1.4d401f\"\n"
      "video.m3u8\n";
  const HlsPlaylist parsed = HlsPlaylistParser::parse("https://example.test/master.m3u8", playlist);
  ASSERT_EQ(parsed.renditions.size(), 1U);
  EXPECT_TRUE(parsed.renditions[0].autoSelect);
  EXPECT_EQ(parsed.renditions[0].channels, "2");
  EXPECT_EQ(parsed.renditions[0].characteristics, "public.accessibility");
  EXPECT_EQ(parsed.renditions[0].instreamId, "CC1");
  ASSERT_EQ(parsed.variants.size(), 1U);
  EXPECT_EQ(parsed.variants[0].averageBandwidth, 900000);
  EXPECT_NEAR(parsed.variants[0].frameRate, 29.97, 0.001);
  EXPECT_EQ(parsed.variants[0].videoRange, "PQ");
  EXPECT_EQ(parsed.variants[0].hdcpLevel, "TYPE-0");
  EXPECT_NEAR(parsed.variants[0].score, 1.5, 0.001);
  EXPECT_EQ(parsed.variants[0].closedCaptions, "NONE");
}

} // namespace
} // namespace coral
