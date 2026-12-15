#include <coral/source/dash/BaseUrlExclusionList.h>
#include <coral/source/dash/DashManifest.h>
#include <coral/source/dash/EmsgBoxScanner.h>
#include <coral/source/dash/EmsgScanningDataSource.h>
#include <coral/source/dash/EmsgParser.h>
#include <coral/source/dash/PlayerEmsgHandler.h>
#include <coral/source/dash/DashManifestLoader.h>

#include <coral/datasource/DataSource.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

namespace coral {
namespace {

TEST(DashManifestTest, ParsesSegmentTemplateTimeline) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT4.0S\">\n"
      "  <Period>\n"
      "    <AdaptationSet mimeType=\"video/mp4\">\n"
      "      <Representation id=\"video\" bandwidth=\"1200000\" width=\"1280\" height=\"720\">\n"
      "        <SegmentTemplate timescale=\"1000\" startNumber=\"1\"\n"
      "            initialization=\"init-$RepresentationID$.mp4\"\n"
      "            media=\"chunk-$RepresentationID$-$Number%05d$.m4s\">\n"
      "          <SegmentTimeline><S t=\"0\" d=\"2000\"/><S d=\"2000\"/></SegmentTimeline>\n"
      "        </SegmentTemplate>\n"
      "      </Representation>\n"
      "    </AdaptationSet>\n"
      "  </Period>\n"
      "</MPD>\n";
  const DashManifest manifest =
      DashManifestParser::parse("https://example.test/media/manifest.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 1U);
  const auto& representation = manifest.representations[0];
  EXPECT_EQ(representation.id, "video");
  EXPECT_EQ(representation.bandwidth, 1200000);
  EXPECT_EQ(representation.width, 1280);
  EXPECT_EQ(representation.segmentUrls.size(), 2U);
  EXPECT_EQ(representation.initializationUrl, "https://example.test/media/init-video.mp4");
  EXPECT_EQ(representation.segmentUrls[0],
            "https://example.test/media/chunk-video-00001.m4s");
}

TEST(DashManifestTest, ExpandsTimeAddressingAndTimelineDurations) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT5.0S\">"
      "<Period><AdaptationSet mimeType=\"video/mp4\"><Representation id=\"v\" bandwidth=\"1\">"
      "<SegmentTemplate timescale=\"1000\" media=\"seg-$Time$.m4s\">"
      "<SegmentTimeline><S t=\"0\" d=\"2000\" r=\"1\"/><S t=\"5000\" d=\"1000\"/></SegmentTimeline>"
      "</SegmentTemplate></Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/a/b.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 1U);
  const auto& representation = manifest.representations[0];
  ASSERT_EQ(representation.segmentUrls.size(), 3U);
  EXPECT_EQ(representation.segmentUrls[0], "https://cdn.test/a/seg-0.m4s");
  EXPECT_EQ(representation.segmentUrls[1], "https://cdn.test/a/seg-2000.m4s");
  EXPECT_EQ(representation.segmentUrls[2], "https://cdn.test/a/seg-5000.m4s");
  ASSERT_EQ(representation.segmentDurationsUs.size(), 3U);
  EXPECT_EQ(representation.segmentDurationsUs[0], 2'000'000);
  EXPECT_EQ(representation.segmentDurationsUs[2], 1'000'000);
}
TEST(DashManifestTest, StoresContentProtection) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT1.0S\"><Period><AdaptationSet mimeType=\"video/mp4\">"
      "<Representation id=\"v\" bandwidth=\"1\">"
      "<ContentProtection schemeIdUri=\"urn:uuid:edef8ba9-79d6-4ace-a3c8-27dcd51d21ed\" "
      "cenc:default_KID=\"00112233-4455-6677-8899-aabbccddeeff\">"
      "<cenc:pssh>AAAA</cenc:pssh></ContentProtection>"
      "<SegmentTemplate timescale=\"1000\" duration=\"1000\" media=\"seg-$Number$.m4s\"/>"
      "</Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/a/b.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 1U);
  const auto& drm = manifest.representations[0].drmInitData;
  ASSERT_FALSE(drm.isEmpty());
  EXPECT_EQ(drm.get(0).type, "urn:uuid:edef8ba9-79d6-4ace-a3c8-27dcd51d21ed");
  EXPECT_EQ(drm.get(0).keyId.size(), 16U);
  EXPECT_EQ(drm.get(0).data.size(), 3U);
}

TEST(DashManifestTest, ParsesPlayReadyMsprPro) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT1.0S\"><Period><AdaptationSet mimeType=\"video/mp4\">"
      "<Representation id=\"v\" bandwidth=\"1\">"
      "<ContentProtection schemeIdUri=\"urn:uuid:9a04f079-9840-4286-ab92-e65be0885f95\" "
      "value=\"2.0\" cenc:default_KID=\"10000000-1000-1000-1000-100000000001\">"
      "<mspr:pro>AQID</mspr:pro></ContentProtection>"
      "<SegmentTemplate timescale=\"1000\" duration=\"1000\" media=\"seg-$Number$.m4s\"/>"
      "</Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/a/b.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 1U);
  const auto& drm = manifest.representations[0].drmInitData;
  ASSERT_FALSE(drm.isEmpty());
  EXPECT_EQ(drm.get(0).type, "urn:uuid:9a04f079-9840-4286-ab92-e65be0885f95");
  EXPECT_EQ(drm.get(0).data, std::vector<uint8_t>({1, 2, 3}));
  EXPECT_EQ(drm.get(0).keyId.size(), 16U);
}

TEST(DashManifestTest, InheritsAdaptationTimelineForSelfClosingRepresentation) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT6.0S\"><Period>"
      "<AdaptationSet mimeType=\"video/mp4\">"
      "<SegmentTemplate timescale=\"1000\" startNumber=\"1\" media=\"seg-$Number$.m4s\"/>"
      "<SegmentTimeline><S t=\"0\" d=\"2000\" r=\"1\"/><S d=\"2000\"/></SegmentTimeline>"
      "<Representation id=\"v\" bandwidth=\"1\"/>"
      "</AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/a/b.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 1U);
  const auto& representation = manifest.representations[0];
  ASSERT_EQ(representation.segmentUrls.size(), 3U);
  EXPECT_EQ(representation.segmentStartTimesUs[0], 0);
  EXPECT_EQ(representation.segmentStartTimesUs[1], 2'000'000);
  EXPECT_EQ(representation.segmentStartTimesUs[2], 4'000'000);
}

TEST(DashManifestTest, ExpandsRepeatToPeriodEnd) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT6.0S\"><Period>"
      "<AdaptationSet mimeType=\"video/mp4\">"
      "<SegmentTemplate timescale=\"1000\" media=\"seg-$Number$.m4s\"/>"
      "<SegmentTimeline><S t=\"0\" d=\"2000\" r=\"-1\"/></SegmentTimeline>"
      "<Representation id=\"v\" bandwidth=\"1\"/>"
      "</AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/a/b.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 1U);
  EXPECT_EQ(manifest.representations[0].segmentUrls.size(), 3U);
}

TEST(DashManifestTest, AppliesSegmentTemplatePresentationTimeOffset) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT3.0S\"><Period>"
      "<AdaptationSet mimeType=\"video/mp4\">"
      "<SegmentTemplate timescale=\"1000\" presentationTimeOffset=\"1000\""
      " media=\"seg-$Time$.m4s\"/>"
      "<SegmentTimeline><S t=\"2000\" d=\"1000\"/></SegmentTimeline>"
      "<Representation id=\"v\" bandwidth=\"1\"/>"
      "</AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/a/b.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 1U);
  const auto& representation = manifest.representations[0];
  ASSERT_EQ(representation.segmentStartTimesUs.size(), 1U);
  EXPECT_EQ(representation.segmentStartTimesUs[0], 1'000'000);
  EXPECT_EQ(representation.segmentUrls[0], "https://cdn.test/a/seg-2000.m4s");
}

TEST(DashManifestTest, ParsesPeriodDurationAndInheritedStart) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT8.0S\">"
      "<Period duration=\"PT4S\"><AdaptationSet mimeType=\"video/mp4\">"
      "<Representation id=\"a\" bandwidth=\"1\"><SegmentBase/>"
      "<BaseURL>a.mp4</BaseURL></Representation></AdaptationSet></Period>"
      "<Period duration=\"PT4S\"><AdaptationSet mimeType=\"video/mp4\">"
      "<Representation id=\"b\" bandwidth=\"1\"><SegmentBase/>"
      "<BaseURL>b.mp4</BaseURL></Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/a/b.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 2U);
  EXPECT_EQ(manifest.representations[0].periodStartUs, 0);
  EXPECT_EQ(manifest.representations[0].periodDurationUs, 4'000'000);
  EXPECT_EQ(manifest.representations[1].periodStartUs, 4'000'000);
  EXPECT_EQ(manifest.representations[1].periodDurationUs, 4'000'000);
}

TEST(DashManifestTest, ComposesMpdAdaptationAndRepresentationBaseUrls) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT2.0S\"><BaseURL>https://cdn.test/root/</BaseURL>"
      "<Period><AdaptationSet mimeType=\"video/mp4\"><BaseURL>video/</BaseURL>"
      "<SegmentTemplate timescale=\"1000\" duration=\"1000\" media=\"seg-$Number$.m4s\"/>"
      "<Representation id=\"v\" bandwidth=\"1\"><BaseURL>rep/</BaseURL></Representation>"
      "</AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://origin.test/manifest.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 1U);
  const auto& representation = manifest.representations[0];
  ASSERT_FALSE(representation.segmentUrls.empty());
  EXPECT_EQ(representation.segmentUrls[0], "https://cdn.test/root/video/rep/seg-1.m4s");
}

TEST(DashManifestTest, UsesTheFirstOfMultipleBaseUrls) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT1.0S\"><Period><AdaptationSet mimeType=\"video/mp4\">"
      "<Representation id=\"v\" bandwidth=\"1\"><BaseURL>first/</BaseURL>"
      "<BaseURL>second/</BaseURL>"
      "<SegmentTemplate timescale=\"1000\" duration=\"1000\" media=\"seg-$Number$.m4s\"/>"
      "</Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://origin.test/manifest.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 1U);
  ASSERT_FALSE(manifest.representations[0].segmentUrls.empty());
  EXPECT_EQ(manifest.representations[0].segmentUrls[0],
      "https://origin.test/first/seg-1.m4s");
}

TEST(DashManifestTest, DecodesEntitiesInSegmentAttributes) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT1.0S\"><Period><AdaptationSet mimeType=\"video/mp4\">"
      "<Representation id=\"v\" bandwidth=\"1\">"
      "<SegmentTemplate timescale=\"1000\" duration=\"1000\""
      " media=\"seg-$Number$.m4s?a=1&amp;b=2\"/>"
      "</Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://origin.test/manifest.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 1U);
  ASSERT_FALSE(manifest.representations[0].segmentUrls.empty());
  EXPECT_EQ(manifest.representations[0].segmentUrls[0],
      "https://origin.test/seg-1.m4s?a=1&b=2");
}

TEST(DashManifestTest, InheritsManifestAndPeriodSegmentTemplates) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT4.0S\">"
      "<SegmentTemplate timescale=\"1000\" duration=\"2000\" media=\"mpd-$Number$.m4s\"/>"
      "<Period><AdaptationSet mimeType=\"video/mp4\">"
      "<Representation id=\"a\" bandwidth=\"1\"/></AdaptationSet></Period>"
      "<Period><SegmentTemplate timescale=\"1000\" duration=\"1000\""
      " media=\"period-$Number$.m4s\"/>"
      "<AdaptationSet mimeType=\"video/mp4\">"
      "<Representation id=\"b\" bandwidth=\"1\"/></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/a/b.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 2U);
  ASSERT_FALSE(manifest.representations[0].segmentUrls.empty());
  ASSERT_FALSE(manifest.representations[1].segmentUrls.empty());
  EXPECT_EQ(manifest.representations[0].segmentUrls[0], "https://cdn.test/a/mpd-1.m4s");
  EXPECT_EQ(manifest.representations[1].segmentUrls[0], "https://cdn.test/a/period-1.m4s");
}

TEST(DashManifestTest, FormatsTimeAndEscapedDollarInTemplates) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT2.0S\"><Period><AdaptationSet mimeType=\"video/mp4\">"
      "<Representation id=\"v\" bandwidth=\"1\">"
      "<SegmentTemplate timescale=\"1000\" media=\"seg-$$-$Time%06d$.m4s\">"
      "<SegmentTimeline><S t=\"2000\" d=\"1000\"/></SegmentTimeline>"
      "</SegmentTemplate></Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/a/b.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 1U);
  ASSERT_EQ(manifest.representations[0].segmentUrls.size(), 1U);
  EXPECT_EQ(manifest.representations[0].segmentUrls[0],
      "https://cdn.test/a/seg-$-002000.m4s");
}

TEST(DashManifestTest, KeepsTrackLanguageLabelAndRole) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT1.0S\"><Period>"
      "<AdaptationSet mimeType=\"audio/mp4\" lang=\"fr\">"
      "<Label>French</Label><Role value=\"main\"/>"
      "<Representation id=\"a\" bandwidth=\"1\">"
      "<SegmentTemplate timescale=\"1000\" duration=\"1000\" media=\"a-$Number$.m4s\"/>"
      "</Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/a.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 1U);
  const auto& representation = manifest.representations[0];
  EXPECT_EQ(representation.language, "fr");
  EXPECT_EQ(representation.label, "French");
  EXPECT_EQ(representation.role, "main");
}

TEST(DashManifestTest, KeepsAccessibilityAndSelectionSet) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT1.0S\"><Period>"
      "<AdaptationSet mimeType=\"audio/mp4\" lang=\"en\" selectionSet=\"audio-set\">"
      "<Accessibility schemeIdUri=\"urn:mpeg:dash:role:2011\" value=\"description\"/>"
      "<Representation id=\"a\" bandwidth=\"1\">"
      "<SegmentTemplate timescale=\"1000\" duration=\"1000\" media=\"a-$Number$.m4s\"/>"
      "</Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/a.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 1U);
  EXPECT_EQ(manifest.representations[0].accessibility, "description");
  EXPECT_EQ(manifest.representations[0].selectionSet, "audio-set");
}

TEST(DashManifestTest, KeepsTextRepresentations) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT2.0S\"><Period>"
      "<AdaptationSet mimeType=\"text/vtt\" lang=\"en\">"
      "<Representation id=\"sub\" bandwidth=\"1\">"
      "<SegmentTemplate timescale=\"1000\" duration=\"1000\" media=\"sub-$Number$.vtt\"/>"
      "</Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/a.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 1U);
  const auto& representation = manifest.representations[0];
  EXPECT_EQ(representation.mimeType, "text/vtt");
  EXPECT_EQ(representation.language, "en");
  ASSERT_EQ(representation.segmentUrls.size(), 2U);
  EXPECT_EQ(representation.segmentUrls[0], "https://cdn.test/sub-1.vtt");
}

TEST(DashManifestTest, KeepsContentProtectionOwnedByEachRepresentation) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT1.0S\"><Period>"
      "<AdaptationSet mimeType=\"video/mp4\">"
      "<ContentProtection schemeIdUri=\"urn:uuid:edef8ba9-79d6-4ace-a3c8-27dcd51d21ed\""
      " cenc:default_KID=\"00112233-4455-6677-8899-aabbccddeeff\"/>"
      "<Representation id=\"one\" bandwidth=\"1\">"
      "<ContentProtection schemeIdUri=\"urn:uuid:9a04f079-9840-4286-ab92-e65be0885f95\""
      " cenc:default_KID=\"ffeeddcc-bbaa-9988-7766-554433221100\"/>"
      "<SegmentTemplate timescale=\"1000\" duration=\"1000\" media=\"one-$Number$.m4s\"/>"
      "</Representation>"
      "<Representation id=\"two\" bandwidth=\"1\">"
      "<SegmentTemplate timescale=\"1000\" duration=\"1000\" media=\"two-$Number$.m4s\"/>"
      "</Representation>"
      "</AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/a.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 2U);
  EXPECT_EQ(manifest.representations[0].drmInitData.size(), 2U);
  EXPECT_EQ(manifest.representations[1].drmInitData.size(), 1U);
}

TEST(DashManifestTest, KeepsKeyIdWithoutPssh) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT1.0S\"><Period>"
      "<AdaptationSet mimeType=\"video/mp4\"><Representation id=\"v\" bandwidth=\"1\">"
      "<ContentProtection schemeIdUri=\"urn:uuid:e2719d58-a985-b3c9-781a-b030af78d30e\""
      " cenc:default_KID=\"00112233-4455-6677-8899-aabbccddeeff\"/>"
      "<SegmentTemplate timescale=\"1000\" duration=\"1000\" media=\"s-$Number$.m4s\"/>"
      "</Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/a.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 1U);
  const auto& drm = manifest.representations[0].drmInitData;
  ASSERT_EQ(drm.size(), 1U);
  EXPECT_EQ(drm.get(0).keyId.size(), 16U);
  EXPECT_TRUE(drm.get(0).data.empty());
}

TEST(DashManifestTest, ParsesSegmentBaseRanges) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT1.0S\">"
      "<Period><AdaptationSet mimeType=\"video/mp4\"><Representation id=\"v\" bandwidth=\"1\">"
      "<BaseURL>media.mp4</BaseURL>"
      "<SegmentBase indexRange=\"100-199\"><Initialization range=\"0-99\"/></SegmentBase>"
      "</Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/a/b.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 1U);
  const auto& representation = manifest.representations[0];
  EXPECT_EQ(representation.indexRangeStart, 100);
  EXPECT_EQ(representation.indexRangeLength, 100);
  EXPECT_EQ(representation.initializationRangeStart, 0);
  EXPECT_EQ(representation.initializationRangeLength, 100);
}

TEST(DashManifestTest, ParsesDynamicMpdMetadata) {
  const std::string mpd =
      "<MPD type=\"dynamic\" minimumUpdatePeriod=\"PT2S\""
      " availabilityStartTime=\"2024-01-01T00:00:00Z\""
      " availabilityEndTime=\"2024-01-02T00:00:00Z\" publishTime=\"2024-01-01T00:00:00Z\""
      " timeShiftBufferDepth=\"PT30S\" suggestedPresentationDelay=\"PT3S\">"
      "<UTCTiming schemeIdUri=\"urn:mpeg:dash:utc:http-iso:2014\" value=\"https://time.test/iso\"/>"
      "<Period><AdaptationSet mimeType=\"video/mp4\"><Representation id=\"v\">"
      "<SegmentTemplate timescale=\"1000\" duration=\"2000\" media=\"s-$Number$.m4s\"/>"
      "</Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/a/b.mpd", mpd);
  EXPECT_TRUE(manifest.dynamic);
  EXPECT_EQ(manifest.availabilityStartTimeMs, 1704067200000LL);
  EXPECT_EQ(manifest.availabilityEndTimeMs, 1704153600000LL);
  EXPECT_EQ(manifest.publishTimeMs, 1704067200000LL);
  EXPECT_EQ(manifest.minimumUpdatePeriodUs, 2'000'000);
  EXPECT_EQ(manifest.timeShiftBufferDepthUs, 30'000'000);
  EXPECT_EQ(manifest.suggestedPresentationDelayUs, 3'000'000);
  EXPECT_EQ(manifest.utcTimingSchemeIdUri, "urn:mpeg:dash:utc:http-iso:2014");
  EXPECT_EQ(manifest.utcTimingValue, "https://time.test/iso");
  EXPECT_FALSE(manifest.needsRefresh(1704067200000LL + 1'000, 1704067200000LL));
  EXPECT_TRUE(manifest.needsRefresh(1704067200000LL + 2'000, 1704067200000LL));
  ASSERT_EQ(manifest.representations.size(), 1U);
  EXPECT_FALSE(manifest.representations[0].segmentUrls.empty());
  EXPECT_GE(manifest.representations[0].segmentUrls.size(), 14U);
  EXPECT_LE(manifest.representations[0].segmentUrls.size(), 16U);
  EXPECT_EQ(manifest.representations[0].segmentStartTimesUs.size(),
      manifest.representations[0].segmentUrls.size());
}

TEST(DashManifestTest, MergesNewDynamicSegments) {
  const std::string oldMpd =
      "<MPD type=\"dynamic\"><Period><AdaptationSet mimeType=\"video/mp4\">"
      "<Representation id=\"v\"><SegmentList timescale=\"1000\" duration=\"2000\">"
      "<SegmentURL media=\"s-0.m4s\"/><SegmentURL media=\"s-1.m4s\"/>"
      "</SegmentList></Representation></AdaptationSet></Period></MPD>";
  const std::string newMpd =
      "<MPD type=\"dynamic\"><Period><AdaptationSet mimeType=\"video/mp4\">"
      "<Representation id=\"v\"><SegmentList timescale=\"1000\" duration=\"2000\">"
      "<SegmentURL media=\"s-0.m4s\"/><SegmentURL media=\"s-1.m4s\"/>"
      "<SegmentURL media=\"s-2.m4s\"/></SegmentList></Representation>"
      "</AdaptationSet></Period></MPD>";
  DashManifest manifest = DashManifestParser::parse("https://cdn.test/a.mpd", oldMpd);
  const DashManifest updated = DashManifestParser::parse("https://cdn.test/a.mpd", newMpd);
  EXPECT_TRUE(manifest.mergeFrom(updated));
  ASSERT_EQ(manifest.representations.size(), 1U);
  EXPECT_EQ(manifest.representations[0].segmentUrls.size(), 3U);
  EXPECT_FALSE(manifest.mergeFrom(updated));
}

TEST(DashManifestTest, ComputesAvailabilityWindow) {
  const std::string mpd =
      "<MPD type=\"dynamic\" availabilityStartTime=\"2024-01-01T00:00:00Z\""
      " timeShiftBufferDepth=\"PT30S\" suggestedPresentationDelay=\"PT3S\">"
      "<Period><AdaptationSet mimeType=\"video/mp4\"><Representation id=\"v\">"
      "<SegmentTemplate timescale=\"1000\" duration=\"2000\" media=\"s-$Number$.m4s\"/>"
      "</Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/a/b.mpd", mpd);
  const auto window = manifest.getAvailabilityWindow(1704067200000LL + 60'000);
  ASSERT_TRUE(window.has_value());
  EXPECT_EQ(window->endUs, 57'000'000);
  EXPECT_EQ(window->startUs, 27'000'000);
}

TEST(DashManifestTest, TrimsSegmentsOutsideAvailabilityWindow) {
  DashManifest manifest;
  manifest.dynamic = true;
  manifest.availabilityStartTimeMs = 0;
  manifest.timeShiftBufferDepthUs = 10'000'000;
  DashRepresentation representation;
  representation.segmentUrls = {"a.m4s", "b.m4s", "c.m4s"};
  representation.segmentStartTimesUs = {0, 5'000'000, 15'000'000};
  representation.segmentDurationsUs = {5'000'000, 5'000'000, 5'000'000};
  manifest.representations.push_back(representation);

  EXPECT_EQ(manifest.trimToAvailabilityWindow(20'000), 2U);
  ASSERT_EQ(manifest.representations[0].segmentUrls.size(), 1U);
  EXPECT_EQ(manifest.representations[0].segmentUrls[0], "c.m4s");
}

TEST(DashManifestTest, KeepsMultipleContentProtectionSchemes) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT4S\"><Period><AdaptationSet mimeType=\"video/mp4\">"
      "<Representation id=\"v\"><BaseURL>a.mp4</BaseURL>"
      "<ContentProtection schemeIdUri=\"urn:uuid:edef8ba9-79d6-4ace-a3c8-27dcd51d21ed\""
      " cenc:default_KID=\"00112233-4455-6677-8899-aabbccddeeff\"/>"
      "<ContentProtection schemeIdUri=\"urn:uuid:9a04f079-9840-4286-ab92-e65be0885f95\""
      " cenc:default_KID=\"ffeeddcc-bbaa-9988-7766-554433221100\"/>"
      "</Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/a.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 1U);
  EXPECT_EQ(manifest.representations[0].drmInitData.size(), 2U);
}
TEST(DashManifestTest, ParsesSegmentList) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT4.0S\">"
      "<Period><AdaptationSet mimeType=\"video/mp4\"><Representation id=\"v\" bandwidth=\"1\">"
      "<SegmentList timescale=\"1000\" duration=\"2000\">"
      "<Initialization sourceURL=\"init.mp4\"/>"
      "<SegmentURL media=\"seg-1.m4s\"/>"
      "<SegmentURL media=\"seg-2.m4s\"/>"
      "</SegmentList></Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/a/b.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 1U);
  const auto& representation = manifest.representations[0];
  EXPECT_EQ(representation.initializationUrl, "https://cdn.test/a/init.mp4");
  ASSERT_EQ(representation.segmentUrls.size(), 2U);
  EXPECT_EQ(representation.segmentUrls[0], "https://cdn.test/a/seg-1.m4s");
  EXPECT_EQ(representation.segmentUrls[1], "https://cdn.test/a/seg-2.m4s");
  EXPECT_EQ(representation.segmentDurationsUs[0], 2'000'000);
}

TEST(DashManifestTest, ParsesSegmentListMediaRanges) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT2.0S\"><Period><AdaptationSet mimeType=\"video/mp4\">"
      "<Representation id=\"v\" bandwidth=\"1\"><SegmentList timescale=\"1000\" duration=\"1000\">"
      "<SegmentURL media=\"media.mp4\" mediaRange=\"100-199\"/>"
      "<SegmentURL media=\"media.mp4\" mediaRange=\"200-299\"/>"
      "</SegmentList></Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/a/b.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 1U);
  const auto& representation = manifest.representations[0];
  ASSERT_EQ(representation.segmentRangeStarts.size(), 2U);
  EXPECT_EQ(representation.segmentRangeStarts[0], 100);
  EXPECT_EQ(representation.segmentRangeLengths[0], 100);
  EXPECT_EQ(representation.segmentRangeStarts[1], 200);
  EXPECT_EQ(representation.segmentRangeLengths[1], 100);
}

TEST(DashManifestTest, RecordsPeriodStarts) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT10.0S\">"
      "<Period id=\"p0\" start=\"PT0.0S\"><AdaptationSet mimeType=\"video/mp4\">"
      "<Representation id=\"v0\" bandwidth=\"1\">"
      "<SegmentTemplate timescale=\"1000\" duration=\"1000\" media=\"p0-$Number$.m4s\"/>"
      "</Representation></AdaptationSet></Period>"
      "<Period id=\"p1\" start=\"PT5.0S\"><AdaptationSet mimeType=\"video/mp4\">"
      "<Representation id=\"v1\" bandwidth=\"1\">"
      "<SegmentTemplate timescale=\"1000\" duration=\"1000\" media=\"p1-$Number$.m4s\"/>"
      "</Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/a/b.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 2U);
  EXPECT_EQ(manifest.representations[0].periodStartUs, 0);
  EXPECT_EQ(manifest.representations[1].periodStartUs, 5'000'000);
}

TEST(DashManifestTest, ResolvesDirectUtcTimingForTheLiveWindow) {
  const std::string mpd =
      "<MPD type=\"dynamic\" availabilityStartTime=\"2020-01-01T00:00:00Z\""
      " minimumUpdatePeriod=\"PT2S\" timeShiftBufferDepth=\"PT30S\""
      " suggestedPresentationDelay=\"PT2S\">"
      "<UTCTiming schemeIdUri=\"urn:mpeg:dash:utc:direct:2014\""
      " value=\"2030-01-01T00:00:00Z\"/>"
      "<Period><AdaptationSet mimeType=\"video/mp4\"><Representation id=\"v\" bandwidth=\"1\">"
      "<SegmentTemplate timescale=\"1000\" duration=\"2000\" media=\"s-$Number$.m4s\"/>"
      "</Representation></AdaptationSet></Period></MPD>";
  const auto path = std::filesystem::temp_directory_path() / "coral-utc-timing.mpd";
  {
    std::ofstream output(path, std::ios::binary);
    output << mpd;
  }
  auto loaded = DashManifestLoader(path.string(), createDefaultDataSourceFactory()).load();
  ASSERT_TRUE(loaded.has_value());
  EXPECT_TRUE(loaded->utcTimingResolved);
  EXPECT_GT(loaded->utcTimingOffsetMs, 0);
  const auto window = loaded->getAvailabilityWindow(
      DashManifestParser::parseUtcDateTimeMs("2030-01-01T00:01:00Z"));
  ASSERT_TRUE(window.has_value());
  EXPECT_EQ(window->endUs - window->startUs, 30'000'000);
  std::filesystem::remove(path);
}

TEST(DashManifestTest, FallsBackToASecondUtcTiming) {
  const std::string mpd =
      "<MPD type=\"dynamic\" availabilityStartTime=\"2020-01-01T00:00:00Z\">"
      "<UTCTiming schemeIdUri=\"urn:mpeg:dash:utc:direct:2014\" value=\"not-a-date\"/>"
      "<UTCTiming schemeIdUri=\"urn:mpeg:dash:utc:direct:2014\" value=\"2030-01-01T00:00:00Z\"/>"
      "<Period><AdaptationSet mimeType=\"video/mp4\"><Representation id=\"v\" bandwidth=\"1\">"
      "<SegmentTemplate timescale=\"1000\" duration=\"2000\" media=\"s-$Number$.m4s\"/>"
      "</Representation></AdaptationSet></Period></MPD>";
  const auto path = std::filesystem::temp_directory_path() / "coral-utc-fallback.mpd";
  {
    std::ofstream output(path, std::ios::binary);
    output << mpd;
  }
  auto loaded = DashManifestLoader(path.string(), createDefaultDataSourceFactory()).load();
  ASSERT_TRUE(loaded.has_value());
  EXPECT_TRUE(loaded->utcTimingResolved);
  EXPECT_GT(loaded->utcTimingOffsetMs, 0);
  std::filesystem::remove(path);
}

TEST(DashManifestTest, ResolvesRelativeBaseUrl) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT1.0S\">"
      "<Period><AdaptationSet><Representation id=\"v\" bandwidth=\"1\" mimeType=\"video/mp4\">"
      "<SegmentTemplate timescale=\"1000\" duration=\"1000\" media=\"seg-$Number$.m4s\"/>"
      "</Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/a/b.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 1U);
  EXPECT_EQ(manifest.representations[0].segmentUrls.size(), 1U);
  EXPECT_EQ(manifest.representations[0].segmentUrls[0], "https://cdn.test/a/seg-1.m4s");
}

TEST(DashManifestTest, ParsesServiceDescriptionAndAvailabilityOffset) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT4S\">"
      "<ServiceDescription><Latency target=\"3.5\" type=\"video\"/>"
      "<PlaybackRate min=\"0.5\" max=\"2\"/></ServiceDescription>"
      "<Period><AdaptationSet mimeType=\"video/mp4\"><Representation id=\"v\" bandwidth=\"1\">"
      "<SegmentTemplate timescale=\"1000\" duration=\"1000\" media=\"s-$Number$.m4s\" "
      "availabilityTimeOffset=\"1.5\" availabilityTimeComplete=\"false\"/>"
      "</Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/live.mpd", mpd);
  EXPECT_TRUE(manifest.serviceDescription.present);
  EXPECT_DOUBLE_EQ(manifest.serviceDescription.targetLatencySeconds, 3.5);
  EXPECT_EQ(manifest.serviceDescription.latencyType, "video");
  EXPECT_DOUBLE_EQ(manifest.serviceDescription.minPlaybackRate, 0.5);
  EXPECT_DOUBLE_EQ(manifest.serviceDescription.maxPlaybackRate, 2.0);
  ASSERT_EQ(manifest.representations.size(), 1U);
  EXPECT_EQ(manifest.representations[0].availabilityTimeOffsetUs, 1'500'000);
  EXPECT_FALSE(manifest.representations[0].availabilityTimeComplete);
}

TEST(DashManifestTest, ParsesEventStreamEvents) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT10S\">"
      "<Period start=\"PT2S\" duration=\"PT8S\">"
      "<EventStream schemeIdUri=\"urn:test:events\" value=\"1\" timescale=\"1000\">"
      "<Event id=\"7\" presentationTime=\"500\" duration=\"1000\">hello</Event>"
      "</EventStream>"
      "<AdaptationSet mimeType=\"video/mp4\"><Representation id=\"v\" bandwidth=\"1\">"
      "<SegmentTemplate timescale=\"1000\" duration=\"1000\" media=\"s-$Number$.m4s\"/>"
      "</Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/live.mpd", mpd);
  ASSERT_EQ(manifest.events.size(), 1U);
  EXPECT_EQ(manifest.events[0].schemeIdUri, "urn:test:events");
  EXPECT_EQ(manifest.events[0].id, "7");
  EXPECT_EQ(manifest.events[0].periodStartUs, 2'000'000);
  EXPECT_EQ(manifest.events[0].presentationTimeUs, 2'500'000);
  EXPECT_EQ(manifest.events[0].durationUs, 1'000'000);
  EXPECT_EQ(manifest.events[0].messageData, "hello");
}

TEST(DashManifestTest, KeepsAlternativeBaseUrls) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT2S\">"
      "<Period><AdaptationSet mimeType=\"video/mp4\">"
      "<BaseURL>https://a.test/media/</BaseURL><BaseURL>https://b.test/media/</BaseURL>"
      "<Representation id=\"v\" bandwidth=\"1\">"
      "<SegmentTemplate timescale=\"1000\" duration=\"1000\" media=\"s-$Number$.m4s\"/>"
      "</Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/live.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 1U);
  ASSERT_EQ(manifest.representations[0].baseUrls.size(), 2U);
  EXPECT_EQ(manifest.representations[0].baseUrls[0], "https://a.test/media/");
  EXPECT_EQ(manifest.representations[0].baseUrls[1], "https://b.test/media/");
  ASSERT_EQ(manifest.representations[0].segmentUrls.size(), 2U);
  EXPECT_EQ(manifest.representations[0].segmentUrls[0], "https://a.test/media/s-1.m4s");
}

TEST(DashManifestTest, SelectsTheNextBaseUrlAfterExclusion) {
  BaseUrlExclusionList exclusion;
  const std::vector<std::string> bases{
      "https://a.test/media/", "https://b.test/media/", "https://c.test/media/"};
  EXPECT_EQ(exclusion.select(bases), bases[0]);
  exclusion.exclude(bases[0]);
  EXPECT_TRUE(exclusion.isExcluded(bases[0]));
  EXPECT_EQ(exclusion.select(bases), bases[1]);
  exclusion.exclude(bases[1]);
  EXPECT_EQ(exclusion.select(bases), bases[2]);
  exclusion.exclude(bases[2]);
  EXPECT_TRUE(exclusion.select(bases).empty());
  exclusion.clear();
  EXPECT_EQ(exclusion.select(bases), bases[0]);
  EXPECT_EQ(exclusion.size(), 0U);
}

TEST(DashManifestTest, ServiceDescriptionLatencyShapesTheLiveWindow) {
  const std::string mpd =
      "<MPD type=\"dynamic\" availabilityStartTime=\"2026-01-01T00:00:00Z\">"
      "<ServiceDescription><Latency target=\"2\" type=\"video\"/></ServiceDescription>"
      "<Period><AdaptationSet mimeType=\"video/mp4\"><Representation id=\"v\" bandwidth=\"1\">"
      "<SegmentTemplate timescale=\"1\" duration=\"2\" media=\"s-$Number$.m4s\"/>"
      "</Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/live.mpd", mpd);
  ASSERT_TRUE(manifest.dynamic);
  const int64_t nowMs = manifest.availabilityStartTimeMs + 10'000;
  const auto window = manifest.getAvailabilityWindow(nowMs);
  ASSERT_TRUE(window.has_value());
  EXPECT_EQ(window->endUs, 8'000'000);
}

TEST(DashManifestTest, ParsesVersionZeroEmsg) {
  std::vector<uint8_t> payload{0, 0, 0, 0};
  auto appendString = [&payload](const std::string& value) {
    payload.insert(payload.end(), value.begin(), value.end());
    payload.push_back(0);
  };
  auto appendUint32 = [&payload](uint32_t value) {
    payload.push_back(static_cast<uint8_t>(value >> 24));
    payload.push_back(static_cast<uint8_t>(value >> 16));
    payload.push_back(static_cast<uint8_t>(value >> 8));
    payload.push_back(static_cast<uint8_t>(value));
  };
  appendString("urn:test:emsg");
  appendString("1");
  appendUint32(1000);
  appendUint32(500);
  appendUint32(1000);
  appendUint32(7);
  const std::string message = "hello";
  payload.insert(payload.end(), message.begin(), message.end());
  const auto events = EmsgParser::parse(payload.data(), payload.size());
  ASSERT_EQ(events.size(), 1U);
  EXPECT_EQ(events[0].schemeIdUri, "urn:test:emsg");
  EXPECT_EQ(events[0].value, "1");
  EXPECT_EQ(events[0].presentationTimeUs, 500'000);
  EXPECT_EQ(events[0].durationUs, 1'000'000);
  EXPECT_EQ(events[0].id, 7U);
  EXPECT_EQ(events[0].messageData, "hello");
}

TEST(DashManifestTest, InheritsAvailabilityTimeOffsetFromAdaptationSet) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT4S\"><Period>"
      "<AdaptationSet mimeType=\"video/mp4\" availabilityTimeOffset=\"0.5\">"
      "<Representation id=\"v\" bandwidth=\"1\">"
      "<SegmentTemplate timescale=\"1000\" duration=\"1000\" media=\"s-$Number$.m4s\"/>"
      "</Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/live.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 1U);
  EXPECT_EQ(manifest.representations[0].availabilityTimeOffsetUs, 500'000);
}

TEST(DashManifestTest, AvailabilityOffsetShiftsTheLiveEdge) {
  const std::string mpd =
      "<MPD type=\"dynamic\" availabilityStartTime=\"2026-01-01T00:00:00Z\">"
      "<ServiceDescription><Latency target=\"2\" type=\"video\"/></ServiceDescription>"
      "<Period><AdaptationSet mimeType=\"video/mp4\" availabilityTimeOffset=\"0.5\">"
      "<Representation id=\"v\" bandwidth=\"1\">"
      "<SegmentTemplate timescale=\"1\" duration=\"1\" media=\"s-$Number$.m4s\"/>"
      "</Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/live.mpd", mpd);
  const auto window = manifest.getAvailabilityWindow(manifest.availabilityStartTimeMs + 10'000);
  ASSERT_TRUE(window.has_value());
  EXPECT_EQ(window->endUs, 8'500'000);
}

TEST(DashManifestTest, PlayerEmsgHandlerForwardsEvents) {
  std::vector<uint8_t> payload{0, 0, 0, 0};
  auto appendString = [&payload](const std::string& value) {
    payload.insert(payload.end(), value.begin(), value.end());
    payload.push_back(0);
  };
  auto appendUint32 = [&payload](uint32_t value) {
    payload.push_back(static_cast<uint8_t>(value >> 24));
    payload.push_back(static_cast<uint8_t>(value >> 16));
    payload.push_back(static_cast<uint8_t>(value >> 8));
    payload.push_back(static_cast<uint8_t>(value));
  };
  appendString("urn:test:emsg");
  appendString("1");
  appendUint32(1000);
  appendUint32(1000);
  appendUint32(1000);
  appendUint32(1);
  int delivered = 0;
  PlayerEmsgHandler handler([&delivered](const EmsgEvent& event) {
    ++delivered;
    EXPECT_TRUE(event.id == 1U || event.id == 2U);
  });
  handler.onEmsgBox(payload.data(), payload.size());
  EXPECT_EQ(delivered, 1);
  ASSERT_EQ(handler.getEvents().size(), 1U);
  handler.reset();
  EXPECT_TRUE(handler.getEvents().empty());
  EmsgEvent duplicate;
  duplicate.id = 1;
  handler.onManifestEvents({duplicate});
  EXPECT_EQ(delivered, 1);
  EmsgEvent manifestEvent;
  manifestEvent.id = 2;
  handler.onManifestEvents({manifestEvent, manifestEvent});
  EXPECT_EQ(delivered, 2);
  EXPECT_EQ(handler.getEvents().size(), 1U);
}

TEST(DashManifestTest, EmsgBoxScannerHandlesSplitReads) {
  std::vector<uint8_t> payload{0, 0, 0, 0};
  auto appendString = [&payload](const std::string& value) {
    payload.insert(payload.end(), value.begin(), value.end());
    payload.push_back(0);
  };
  auto appendUint32 = [&payload](uint32_t value) {
    payload.push_back(static_cast<uint8_t>(value >> 24));
    payload.push_back(static_cast<uint8_t>(value >> 16));
    payload.push_back(static_cast<uint8_t>(value >> 8));
    payload.push_back(static_cast<uint8_t>(value));
  };
  appendString("urn:test:emsg");
  appendString("1");
  appendUint32(1000);
  appendUint32(1000);
  appendUint32(1000);
  appendUint32(1);
  const uint32_t boxSize = static_cast<uint32_t>(payload.size() + 8);
  std::vector<uint8_t> box{static_cast<uint8_t>(boxSize >> 24),
      static_cast<uint8_t>(boxSize >> 16), static_cast<uint8_t>(boxSize >> 8),
      static_cast<uint8_t>(boxSize), 'e', 'm', 's', 'g'};
  box.insert(box.end(), payload.begin(), payload.end());
  EmsgBoxScanner scanner;
  EXPECT_TRUE(scanner.feed(box.data(), 10).empty());
  const auto events = scanner.feed(box.data() + 10, box.size() - 10);
  ASSERT_EQ(events.size(), 1U);
  EXPECT_EQ(events[0].id, 1U);
}

TEST(DashManifestTest, EmsgScanningDataSourceForwardsBoxes) {
  std::vector<uint8_t> payload{0, 0, 0, 0};
  auto appendString = [&payload](const std::string& value) {
    payload.insert(payload.end(), value.begin(), value.end());
    payload.push_back(0);
  };
  auto appendUint32 = [&payload](uint32_t value) {
    payload.push_back(static_cast<uint8_t>(value >> 24));
    payload.push_back(static_cast<uint8_t>(value >> 16));
    payload.push_back(static_cast<uint8_t>(value >> 8));
    payload.push_back(static_cast<uint8_t>(value));
  };
  appendString("urn:test:emsg");
  appendString("1");
  appendUint32(1000);
  appendUint32(1000);
  appendUint32(1000);
  appendUint32(1);
  const uint32_t boxSize = static_cast<uint32_t>(payload.size() + 8);
  std::vector<uint8_t> box{static_cast<uint8_t>(boxSize >> 24),
      static_cast<uint8_t>(boxSize >> 16), static_cast<uint8_t>(boxSize >> 8),
      static_cast<uint8_t>(boxSize), 'e', 'm', 's', 'g'};
  box.insert(box.end(), payload.begin(), payload.end());
  int delivered = 0;
  auto handler = std::make_shared<PlayerEmsgHandler>(
      [&delivered](const EmsgEvent&) { ++delivered; });
  AVDataSourceFactory factory = [box](const std::string&) {
    return std::make_shared<AVByteArrayDataSource>(box);
  };
  EmsgScanningDataSource source(factory, handler);
  ASSERT_TRUE(source.open("memory://emsg"));
  std::vector<uint8_t> buffer(box.size());
  const int read = source.readAt(0, buffer.data(), 0, buffer.size());
  EXPECT_GT(read, 0);
  EXPECT_EQ(delivered, 1);
  source.close();
}

TEST(DashManifestTest, SegmentListRecordsSegmentStartTimes) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT4S\"><Period>"
      "<AdaptationSet mimeType=\"video/mp4\"><Representation id=\"v\" bandwidth=\"1\">"
      "<SegmentList timescale=\"1000\" duration=\"2000\">"
      "<SegmentURL media=\"s-0.m4s\"/><SegmentURL media=\"s-1.m4s\"/>"
      "</SegmentList></Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/live.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 1U);
  const auto& representation = manifest.representations[0];
  ASSERT_EQ(representation.segmentStartTimesUs.size(), 2U);
  EXPECT_EQ(representation.segmentStartTimesUs[0], 0);
  EXPECT_EQ(representation.segmentStartTimesUs[1], 2'000'000);
}

TEST(DashManifestTest, PlayerEmsgHandlerSchedulesManifestEvents) {
  int delivered = 0;
  PlayerEmsgHandler handler([&delivered](const EmsgEvent&) { ++delivered; });
  EmsgEvent event;
  event.id = 11;
  event.presentationTimeUs = 1'000'000;
  handler.scheduleManifestEvents({event});
  handler.onPlaybackPosition(500'000);
  EXPECT_EQ(delivered, 0);
  handler.onPlaybackPosition(1'500'000);
  EXPECT_EQ(delivered, 1);
  handler.onPlaybackPosition(2'000'000);
  EXPECT_EQ(delivered, 1);
}

TEST(DashManifestTest, SegmentListKeepsInitializationAndMediaRanges) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT4S\"><Period>"
      "<AdaptationSet mimeType=\"video/mp4\"><Representation id=\"v\">"
      "<SegmentList timescale=\"1000\" duration=\"2000\">"
      "<Initialization sourceURL=\"frag.mp4\" range=\"0-804\"/>"
      "<SegmentURL media=\"frag.mp4\" mediaRange=\"805-1000\"/>"
      "<SegmentURL media=\"frag.mp4\" mediaRange=\"1001-2000\"/>"
      "</SegmentList></Representation></AdaptationSet></Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/frag.mpd", mpd);
  ASSERT_EQ(manifest.representations.size(), 1U);
  const auto& representation = manifest.representations[0];
  EXPECT_EQ(representation.initializationUrl, "https://cdn.test/frag.mp4");
  EXPECT_EQ(representation.initializationRangeStart, 0);
  EXPECT_EQ(representation.initializationRangeLength, 805);
  ASSERT_EQ(representation.segmentRangeStarts.size(), 2U);
  EXPECT_EQ(representation.segmentRangeStarts[0], 805);
  EXPECT_EQ(representation.segmentRangeLengths[0], 196);
}

TEST(DashManifestTest, PreservesPeriodAndAdaptationSetGrouping) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT4S\"><Period id=\"p0\">"
      "<AdaptationSet id=\"video\" mimeType=\"video/mp4\"><Representation id=\"v\" bandwidth=\"1\"/></AdaptationSet>"
      "<AdaptationSet id=\"audio-en\" mimeType=\"audio/mp4\" lang=\"en\"><Representation id=\"a1\" bandwidth=\"1\"/></AdaptationSet>"
      "<AdaptationSet id=\"audio-fr\" mimeType=\"audio/mp4\" lang=\"fr\"><Representation id=\"a2\" bandwidth=\"1\"/></AdaptationSet>"
      "</Period></MPD>";
  const DashManifest manifest = DashManifestParser::parse("https://cdn.test/live.mpd", mpd);
  ASSERT_EQ(manifest.periods.size(), 1U);
  EXPECT_EQ(manifest.periods[0].id, "p0");
  ASSERT_EQ(manifest.periods[0].adaptationSets.size(), 3U);
  EXPECT_EQ(manifest.periods[0].adaptationSets[1].language, "en");
  EXPECT_EQ(manifest.periods[0].adaptationSets[2].language, "fr");
  ASSERT_EQ(manifest.periods[0].adaptationSets[1].representations.size(), 1U);
  EXPECT_EQ(manifest.periods[0].adaptationSets[1].representations[0].id, "a1");
}

TEST(DashManifestTest, ResolvesMpdLocation) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT2S\"><Location>live/updated.mpd</Location>"
      "<Period><AdaptationSet mimeType=\"video/mp4\"><Representation id=\"v\"/></AdaptationSet></Period></MPD>";
  const auto manifest = DashManifestParser::parse("https://cdn.test/path/manifest.mpd", mpd);
  EXPECT_EQ(manifest.location, "https://cdn.test/path/live/updated.mpd");
}

TEST(DashManifestTest, LoaderFollowsMpdLocation) {
  const auto directory = std::filesystem::temp_directory_path() / "coral_dash_location";
  std::filesystem::create_directories(directory);
  const auto root = directory / "root.mpd";
  const auto next = directory / "next.mpd";
  {
    std::ofstream file(root, std::ios::binary | std::ios::trunc);
    file << "<MPD mediaPresentationDuration=\"PT2S\"><Location>next.mpd</Location>"
            "<Period><AdaptationSet mimeType=\"video/mp4\"><Representation id=\"v\"/>"
            "</AdaptationSet></Period></MPD>";
  }
  {
    std::ofstream file(next, std::ios::binary | std::ios::trunc);
    file << "<MPD mediaPresentationDuration=\"PT2S\"><Period>"
            "<AdaptationSet mimeType=\"video/mp4\"><Representation id=\"next\"/>"
            "</AdaptationSet></Period></MPD>";
  }
  DashManifestLoader loader(root.string(), createDefaultDataSourceFactory());
  const auto first = loader.load();
  ASSERT_TRUE(first.has_value());
  ASSERT_EQ(first->representations.size(), 1U);
  EXPECT_EQ(first->representations.front().id, "v");
  EXPECT_EQ(loader.getCurrentUrl(), next.string());
  const auto second = loader.load();
  ASSERT_TRUE(second.has_value());
  ASSERT_EQ(second->representations.size(), 1U);
  EXPECT_EQ(second->representations.front().id, "next");
}

TEST(DashManifestTest, ParsesProgramInformation) {
  const std::string mpd =
      "<MPD mediaPresentationDuration=\"PT2S\"><ProgramInformation>"
      "<Title>T</Title><Source>S</Source><Copyright>C</Copyright><Lang>en</Lang>"
      "<MoreInformationURL>https://example.test/info</MoreInformationURL>"
      "</ProgramInformation><Period><AdaptationSet mimeType=\"video/mp4\">"
      "<Representation id=\"v\"/></AdaptationSet></Period></MPD>";
  const auto manifest = DashManifestParser::parse("https://cdn.test/manifest.mpd", mpd);
  EXPECT_EQ(manifest.programInformation.title, "T");
  EXPECT_EQ(manifest.programInformation.source, "S");
  EXPECT_EQ(manifest.programInformation.copyright, "C");
  EXPECT_EQ(manifest.programInformation.language, "en");
  EXPECT_EQ(manifest.programInformation.moreInformationUrl, "https://example.test/info");
}

} // namespace
} // namespace coral
