#include <coral/source/StreamingUrl.h>

#include <gtest/gtest.h>

namespace coral {
namespace {

TEST(StreamingUrlTest, RecognizesTheStandardSuffixes) {
  EXPECT_EQ(classifyStreamingUrl("https://example.test/live/index.m3u8"),
      StreamingUrlType::kHls);
  EXPECT_EQ(classifyStreamingUrl("https://example.test/live/index.mpd"),
      StreamingUrlType::kDash);
  EXPECT_EQ(classifyStreamingUrl(
                "https://playready.directtaps.net/smoothstreaming/SSWSS720H264/"
                "SuperSpeedway_720.ism/Manifest"),
      StreamingUrlType::kSmoothStreaming);
  EXPECT_EQ(classifyStreamingUrl("https://example.test/video.mp4"),
      StreamingUrlType::kProgressive);
}

TEST(StreamingUrlTest, IgnoresQueryAndFragmentForSuffixMatching) {
  EXPECT_EQ(classifyStreamingUrl("https://example.test/index.m3u8?token=abc#x"),
      StreamingUrlType::kHls);
  EXPECT_EQ(classifyStreamingUrl("https://example.test/index.mpd?token=abc"),
      StreamingUrlType::kDash);
}

TEST(StreamingUrlTest, RecognizesAzureDynamicPackagingForms) {
  EXPECT_EQ(classifyStreamingUrl(
                "https://account.origin.mediaservices.windows.net/asset/azure.ism/manifest"),
      StreamingUrlType::kSmoothStreaming);
  EXPECT_EQ(classifyStreamingUrl(
                "https://account.origin.mediaservices.windows.net/asset/"
                "azure.ism/manifest(format=m3u8-aapl)"),
      StreamingUrlType::kHls);
  EXPECT_EQ(classifyStreamingUrl(
                "https://account.origin.mediaservices.windows.net/asset/"
                "azure.ism/manifest(format=mpd-time-csf)"),
      StreamingUrlType::kDash);
}

TEST(StreamingUrlTest, AcceptsLowercaseSmoothManifestAndQueryFormats) {
  EXPECT_EQ(classifyStreamingUrl(
                "https://example.test/asset.ism/manifest"),
      StreamingUrlType::kSmoothStreaming);
  EXPECT_EQ(classifyStreamingUrl(
                "https://example.test/asset.ism/manifest?format=mpd-time-csf"),
      StreamingUrlType::kDash);
  EXPECT_EQ(classifyStreamingUrl(
                "https://example.test/asset.ism/manifest?format=m3u8-aapl"),
      StreamingUrlType::kHls);
}

} // namespace
} // namespace coral
