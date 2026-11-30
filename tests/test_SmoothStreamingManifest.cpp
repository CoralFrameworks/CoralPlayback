#include <coral/source/smoothstreaming/SmoothStreamingManifestParser.h>
#include <coral/source/smoothstreaming/SmoothStreamingMediaSourceFactory.h>

#include "source/smoothstreaming/SmoothStreamingInitSegment.h"
#include "source/smoothstreaming/SsChunkSource.h"

#include <coral/upstream/DefaultAllocator.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>

namespace coral {
namespace {

const char* kSmoothManifest =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
    "<SmoothStreamingMedia MajorVersion=\"2\" MinorVersion=\"1\" Duration=\"40040000\">"
    "<StreamIndex Chunks=\"2\" DisplayWidth=\"1280\" Type=\"video\" MaxWidth=\"1280\""
    " Url=\"QualityLevels({bitrate})/Fragments(video={start time})\" MaxHeight=\"720\""
    " QualityLevels=\"2\" Name=\"video\" DisplayHeight=\"720\">"
    "<QualityLevel Index=\"0\" Bitrate=\"2962000\" FourCC=\"H264\" MaxWidth=\"1280\""
    " MaxHeight=\"720\" CodecPrivateData=\"000000016764001FAC2CA501\"/>"
    "<QualityLevel Index=\"1\" Bitrate=\"2056000\" FourCC=\"H264\" MaxWidth=\"992\""
    " MaxHeight=\"560\" CodecPrivateData=\"000000016764001EAC2CA503\"/>"
    "<c d=\"20020000\"/><c d=\"20020000\"/>"
    "</StreamIndex>"
    "<Protection><ProtectionHeader SystemID=\"9a04f079-9840-4286-ab92-e65be0885f95\">"
    "AAAA</ProtectionHeader></Protection>"
    "</SmoothStreamingMedia>";

TEST(SmoothStreamingManifestTest, ParsesStreamQualitiesAndFragments) {
  const auto manifest = SmoothStreamingManifestParser::parse(
      "https://playready.directtaps.net/smoothstreaming/SSWSS720H264PR/SuperSpeedway_720.ism/Manifest",
      kSmoothManifest);
  ASSERT_EQ(manifest.streams.size(), 1U);
  const auto& stream = manifest.streams[0];
  EXPECT_EQ(stream.type, "video");
  EXPECT_EQ(stream.timescale, 10'000'000);
  EXPECT_EQ(stream.qualities.size(), 2U);
  EXPECT_EQ(stream.qualities[0].bitrate, 2962000);
  EXPECT_EQ(stream.qualities[0].codecPrivateData.size(), 12U);
  ASSERT_EQ(stream.fragments.size(), 2U);
  EXPECT_EQ(stream.getChunkStartUs(1), 2'002'000);
  EXPECT_EQ(stream.getChunkDurationUs(0), 2'002'000);
  EXPECT_EQ(stream.buildRequestUri(0, 1),
      "https://playready.directtaps.net/smoothstreaming/SSWSS720H264PR/"
      "SuperSpeedway_720.ism/QualityLevels(2962000)/Fragments(video=20020000)");
  EXPECT_TRUE(manifest.isProtected());
  EXPECT_EQ(manifest.protectionSystemId, "9a04f079-9840-4286-ab92-e65be0885f95");
  EXPECT_FALSE(manifest.protectionData.empty());
  EXPECT_EQ(manifest.getDurationUs(), 4'004'000);
}

TEST(SmoothStreamingManifestTest, BuildsVideoInitializationSegment) {
  const auto manifest = SmoothStreamingManifestParser::parse(
      "https://example.test/a/Manifest", kSmoothManifest);
  ASSERT_EQ(manifest.streams.size(), 1U);
  const auto init = buildSmoothStreamingVideoInitSegment(
      manifest.streams[0], manifest.streams[0].qualities[0],
      manifest.durationTicks, manifest.timescale);
  ASSERT_GE(init.size(), 8U);
  auto boxType = [&init](const size_t offset) {
    return std::string(reinterpret_cast<const char*>(init.data() + offset + 4), 4);
  };
  EXPECT_EQ(boxType(0), "ftyp");
  const auto readU32 = [&init](const size_t offset) {
    return (static_cast<uint32_t>(init[offset]) << 24) |
        (static_cast<uint32_t>(init[offset + 1]) << 16) |
        (static_cast<uint32_t>(init[offset + 2]) << 8) |
        static_cast<uint32_t>(init[offset + 3]);
  };
  const size_t moovOffset = readU32(0);
  ASSERT_LE(moovOffset + 8, init.size());
  EXPECT_EQ(boxType(moovOffset), "moov");
  EXPECT_EQ(moovOffset + readU32(moovOffset), init.size());
}

TEST(SmoothStreamingManifestTest, ParsesUtf16Manifest) {
  const std::string ascii =
      "<SmoothStreamingMedia MajorVersion=\"2\" MinorVersion=\"1\" Duration=\"20000000\">"
      "<StreamIndex Chunks=\"1\" Type=\"audio\" TimeScale=\"10000000\" Url=\"a/{start_time}\">"
      "<QualityLevel Index=\"0\" Bitrate=\"128000\" FourCC=\"AACL\" Channels=\"2\""
      " SamplingRate=\"44100\" CodecPrivateData=\"1210\"/><c d=\"20000000\"/></StreamIndex>"
      "</SmoothStreamingMedia>";
  std::string utf16("\xFF\xFE", 2);
  for (const char c : ascii) {
    utf16.push_back(c);
    utf16.push_back(0);
  }
  const auto manifest = SmoothStreamingManifestParser::parse(
      "https://example.test/a/Manifest", utf16);
  ASSERT_EQ(manifest.streams.size(), 1U);
  EXPECT_EQ(manifest.streams[0].qualities.size(), 1U);
  EXPECT_EQ(manifest.streams[0].qualities[0].bitrate, 128000);
}

TEST(SmoothStreamingManifestTest, BuildsAudioInitializationSegment) {
  const std::string audioManifest =
      "<SmoothStreamingMedia MajorVersion=\"2\" MinorVersion=\"1\" Duration=\"20000000\">"
      "<StreamIndex Chunks=\"1\" Type=\"audio\" TimeScale=\"10000000\""
      " Url=\"QualityLevels({bitrate})/Fragments(audio={start time})\">"
      "<QualityLevel Index=\"0\" Bitrate=\"128000\" FourCC=\"AACL\" SamplingRate=\"44100\""
      " Channels=\"2\" CodecPrivateData=\"1210\"/><c d=\"20000000\"/></StreamIndex>"
      "</SmoothStreamingMedia>";
  const auto manifest = SmoothStreamingManifestParser::parse(
      "https://example.test/a/Manifest", audioManifest);
  const auto init = buildSmoothStreamingAudioInitSegment(
      manifest.streams[0], manifest.streams[0].qualities[0],
      manifest.durationTicks, manifest.timescale);
  ASSERT_GE(init.size(), 8U);
  EXPECT_EQ(std::string(reinterpret_cast<const char*>(init.data() + 4), 4), "ftyp");
  const char moov[] = "moov";
  EXPECT_NE(std::search(init.begin(), init.end(), moov, moov + 4), init.end());
}

TEST(SmoothStreamingManifestTest, BuildsPlayReadyPssh) {
  const auto pssh = buildSmoothStreamingPssh(
      "9a04f079-9840-4286-ab92-e65be0885f95", {0x01, 0x02});
  ASSERT_EQ(pssh.size(), 8U + 4U + 16U + 4U + 2U);
  EXPECT_EQ(std::string(reinterpret_cast<const char*>(pssh.data() + 4), 4), "pssh");
  EXPECT_EQ(pssh[12], 0x9A);
  EXPECT_EQ(pssh[13], 0x04);
}

TEST(SmoothStreamingManifestTest, ChunkSourceSelectsQualityAndTimeline) {
  const auto manifest = SmoothStreamingManifestParser::parse(
      "https://example.test/a/Manifest", kSmoothManifest);
  SsChunkSource source(manifest.streams[0]);
  EXPECT_EQ(source.getChunkCount(), 2U);
  EXPECT_EQ(source.getQualityCount(), 2U);
  EXPECT_EQ(source.getChunkIndexForTime(0), 0U);
  EXPECT_EQ(source.getChunkIndexForTime(2'002'000), 1U);
  EXPECT_EQ(source.getChunkIndexForTime(4'004'000), 2U);

  auto chunk = source.getChunk(1);
  EXPECT_EQ(chunk.startTimeUs, 2'002'000);
  EXPECT_EQ(chunk.uri,
      "https://example.test/a/QualityLevels(2962000)/Fragments(video=20020000)");

  source.selectQuality(1);
  chunk = source.getChunk(0);
  EXPECT_EQ(chunk.uri, "https://example.test/a/QualityLevels(2056000)/Fragments(video=0)");
}

TEST(SmoothStreamingManifestTest, ClearManifestHasNoProtection) {
  const std::string clear =
      "<SmoothStreamingMedia MajorVersion=\"2\" MinorVersion=\"1\" Duration=\"20000000\">"
      "<StreamIndex Chunks=\"1\" Type=\"audio\" TimeScale=\"10000000\" Url=\"a/{start_time}\">"
      "<QualityLevel Index=\"0\" Bitrate=\"128000\" FourCC=\"AACL\" SamplingRate=\"44100\""
      " Channels=\"2\" CodecPrivateData=\"1210\"/><c d=\"20000000\"/></StreamIndex>"
      "</SmoothStreamingMedia>";
  const auto manifest = SmoothStreamingManifestParser::parse("https://cdn.test/a/Manifest", clear);
  ASSERT_EQ(manifest.streams.size(), 1U);
  EXPECT_FALSE(manifest.isProtected());
  EXPECT_EQ(manifest.streams[0].buildRequestUri(0, 0), "https://cdn.test/a/a/0");
}

TEST(SmoothStreamingManifestTest, ReportsTheDvrWindow) {
  const char* manifestText =
      "<SmoothStreamingMedia MajorVersion=\"2\" MinorVersion=\"1\" "
      "Duration=\"40040000\" DVRWindowLength=\"20020000\">"
      "<StreamIndex Chunks=\"1\" Type=\"video\" Url=\"QualityLevels({bitrate})/Fragments(video={start time})\">"
      "<QualityLevel Index=\"0\" Bitrate=\"2962000\" FourCC=\"H264\"/>"
      "<c d=\"20020000\"/></StreamIndex></SmoothStreamingMedia>";
  const auto manifest = SmoothStreamingManifestParser::parse(
      "https://example.test/Manifest", manifestText);
  EXPECT_EQ(manifest.getDvrWindowUs(), 2'002'000);
}

} // namespace
} // namespace coral

#if defined(_WIN32)
TEST(SmoothStreamingManifestTest, ExportsLocalVideoMp4WhenRequested) {
  const char* url = std::getenv("CORAL_SMOOTH_EXPORT_URL");
  const char* path = std::getenv("CORAL_SMOOTH_EXPORT_PATH");
  if (url == nullptr || path == nullptr) {
    GTEST_SKIP() << "set CORAL_SMOOTH_EXPORT_URL and CORAL_SMOOTH_EXPORT_PATH";
  }
  EXPECT_TRUE(coral::SmoothStreamingMediaSourceFactory::exportLocalVideoMp4(
      url, path, 3));
  EXPECT_TRUE(std::filesystem::exists(path));
}
#endif

