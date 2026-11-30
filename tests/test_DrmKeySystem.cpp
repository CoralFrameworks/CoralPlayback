#include <coral/drm/DrmKeySystem.h>
#include <coral/drm/DrmSessionManagerProvider.h>

#include <gtest/gtest.h>

namespace coral {
namespace {

TEST(DrmKeySystemTest, MapsUuidAndPlatformNames) {
  EXPECT_EQ(drmKeySystemForType(
                "urn:uuid:9a04f079-9840-4286-ab92-e65be0885f95"),
      DrmKeySystem::kPlayReady);
  EXPECT_EQ(drmKeySystemForName("com.microsoft.playready"), DrmKeySystem::kPlayReady);
  EXPECT_EQ(drmKeySystemForType(
                "urn:uuid:edef8ba9-79d6-4ace-a3c8-27dcd51d21ed"),
      DrmKeySystem::kWidevine);
  EXPECT_EQ(drmKeySystemForName("org.w3.clearkey"), DrmKeySystem::kClearKey);
  EXPECT_EQ(drmKeySystemForName("unknown"), DrmKeySystem::kUnknown);
}

TEST(DrmKeySystemTest, FindsTheMatchingSchemeAndUri) {
  DrmInitData initData;
  DrmSchemeInitData widevine;
  widevine.type = "urn:uuid:edef8ba9-79d6-4ace-a3c8-27dcd51d21ed";
  widevine.data = {1, 2};
  initData.add(widevine);
  DrmSchemeInitData playready;
  playready.type = "urn:uuid:9a04f079-9840-4286-ab92-e65be0885f95";
  playready.data = {3, 4};
  initData.add(std::move(playready));

  ASSERT_NE(findDrmScheme(initData, DrmKeySystem::kPlayReady), nullptr);
  EXPECT_EQ(findDrmScheme(initData, DrmKeySystem::kPlayReady)->data,
      std::vector<uint8_t>({3, 4}));
  EXPECT_EQ(std::string(drmKeySystemUri(DrmKeySystem::kWidevine)),
      "urn:uuid:edef8ba9-79d6-4ace-a3c8-27dcd51d21ed");
}

TEST(DrmSessionManagerProviderTest, DefaultReturnsTheConfiguredManager) {
  auto manager = std::make_shared<NoDrmSessionManager>();
  DefaultDrmSessionManagerProvider provider(manager);
  DrmInitData initData;
  EXPECT_EQ(provider.get(initData), manager);
}

TEST(DrmSessionManagerProviderTest, PlatformProviderChoosesTheKeySystem) {
  auto manager = std::make_shared<NoDrmSessionManager>();
  DrmKeySystem selected = DrmKeySystem::kUnknown;
  PlatformDrmSessionManagerProvider provider(
      [&selected, manager](DrmKeySystem keySystem, const DrmInitData&) {
        selected = keySystem;
        return manager;
      });
  DrmInitData initData;
  DrmSchemeInitData playready;
  playready.type = "urn:uuid:9a04f079-9840-4286-ab92-e65be0885f95";
  playready.data = {1};
  initData.add(std::move(playready));
  EXPECT_EQ(provider.get(initData), manager);
  EXPECT_EQ(selected, DrmKeySystem::kPlayReady);
}

} // namespace
} // namespace coral
