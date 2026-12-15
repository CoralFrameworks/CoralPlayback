#include <coral/source/dash/DashManifestLoader.h>

#include <coral/datasource/DataSource.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

namespace coral {
namespace {

TEST(DashManifestLoaderTest, LoadsLocalManifest) {
  const auto path = std::filesystem::temp_directory_path() / "coral_manifest_loader.mpd";
  {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << "<MPD mediaPresentationDuration=\"PT4S\"><Period>"
            "<AdaptationSet mimeType=\"video/mp4\"><Representation id=\"v\">"
            "<SegmentList duration=\"2\"><SegmentURL media=\"a.m4s\"/>"
            "<SegmentURL media=\"b.m4s\"/></SegmentList>"
            "</Representation></AdaptationSet></Period></MPD>";
  }
  DashManifestLoader loader(path.string(), createDefaultDataSourceFactory());
  const auto manifest = loader.load();
  ASSERT_TRUE(manifest.has_value());
  EXPECT_EQ(manifest->durationUs, 4'000'000);
  ASSERT_EQ(manifest->representations.size(), 1U);
  EXPECT_EQ(manifest->representations[0].segmentUrls.size(), 2U);
  std::filesystem::remove(path);
}

} // namespace
} // namespace coral
