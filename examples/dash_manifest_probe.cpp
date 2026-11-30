#include <coral/source/dash/DashManifestLoader.h>

#include <datasource/DataSource.h>

#include <cstdio>
#include <string>

int main(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr, "usage: %s <mpd-url>\n", argv[0]);
    return 2;
  }
  const std::string url = argv[1];
  coral::DashManifestLoader loader(url, coral::createDefaultDataSourceFactory());
  const auto manifest = loader.load();
  if (!manifest.has_value()) {
    std::fprintf(stderr, "parse failed: %s\n", url.c_str());
    return 1;
  }
  size_t segmentCount = 0;
  size_t initializedCount = 0;
  for (const auto& representation : manifest->representations) {
    segmentCount += representation.segmentUrls.size();
    if (!representation.initializationUrl.empty()) {
      ++initializedCount;
    }
  }
  std::printf("representations=%zu segments=%zu init=%zu dynamic=%d\n",
      manifest->representations.size(), segmentCount, initializedCount,
      manifest->dynamic ? 1 : 0);
  for (const auto& representation : manifest->representations) {
    std::printf("  id=%s mime=%s lang=%s segments=%zu\n", representation.id.c_str(),
        representation.mimeType.c_str(), representation.language.c_str(),
        representation.segmentUrls.size());
  }
  return manifest->representations.empty() ? 1 : 0;
}
