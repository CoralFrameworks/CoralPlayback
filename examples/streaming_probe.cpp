/*
 * Copyright (C) 2026 The Coral Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

/**
 * A minimal streaming probe for HLS and DASH urls.
 *
 * <p>Unlike the window demo this does not run the picture through the effect graph's platform
 * converter. It installs a counting VideoFrameSink, so it can validate that a manifest, its
 * playlists, segments and decoder produced frames even on a host whose effect backend cannot convert
 * the decoder's pixel format. It also prints the track groups and the first/last frame position,
 * which is what the ExoPlayer catalog runs use as their online smoke signal.
 *
 * <pre>
 *   streaming_probe.exe <m3u8|mpd url> [--frames N] [--timeout S] [--drm playready|widevine]
 *       [--license URL]
 * </pre>
 */

#include <coral/playback/LivePlayer.h>
#include <coral/playback/VideoFrameSink.h>

#include <effect/VideoFrameInputNode.h>

#include <media/Format.h>
#include <media/PixelBuffer.h>

#include <coral/drm/ClearKeyDrmSession.h>
#include <coral/drm/DrmSession.h>
#include <coral/source/MediaItem.h>
#include <coral/source/MediaSourceFactory.h>
#include <coral/source/StreamingUrl.h>

#include <map>
#include <vector>

#if defined(_WIN32)
#include <coral/drm/win/WinHttpDrmLicenseCallback.h>
#include <coral/drm/win/WindowsContentDecryptionModule.h>
#include <coral/playback/win32/WindowsPlaybackBackend.h>
#include <coral/playback/win32/Win32WindowSurface.h>
#include <windows.h>
#include <objbase.h>
#endif

#if defined(CORAL_ENABLE_HLS)
#include <coral/source/hls/HlsMediaSourceFactory.h>
#endif
#if defined(CORAL_ENABLE_DASH)
#include <coral/source/dash/DashMediaSourceFactory.h>
#endif
#if defined(CORAL_ENABLE_SMOOTHSTREAMING)
#include <coral/source/smoothstreaming/SmoothStreamingMediaSourceFactory.h>
#endif

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>

namespace {

class CountingSink final : public coral::VideoFrameSink {
public:
  void setInputFormat(const std::shared_ptr<coral::MediaFormat>& format) override {
    if (format != nullptr) {
      width.store(format->getWidth());
      height.store(format->getHeight());
    }
  }

  bool submit(std::shared_ptr<coral::AVPixelBuffer> frame, const int64_t positionUs) override {
    if (frame == nullptr) {
      return false;
    }
    if (frameCount.fetch_add(1) == 0) {
      firstPositionUs.store(positionUs);
    }
    lastPositionUs.store(positionUs);
    frame->release();
    return true;
  }

  void discard(std::shared_ptr<coral::AVPixelBuffer> frame) override {
    if (frame != nullptr) {
      frame->release();
    }
  }

  void flush() override {}

  std::atomic<int64_t> frameCount{0};
  std::atomic<int64_t> firstPositionUs{0};
  std::atomic<int64_t> lastPositionUs{0};
  std::atomic<int> width{0};
  std::atomic<int> height{0};
  std::atomic<int> frameWidth{0};
  std::atomic<int> frameHeight{0};
};

class Listener final : public coral::Player::EventListener {
public:
  void onPlayerError(const std::string& message) override {
    error.store(true);
    errorMessage = message;
  }

  void onPlaybackStateChanged(const coral::Player::State& state) override {
    playbackState.store(static_cast<int>(state));
  }

  std::atomic<bool> error{false};
  std::atomic<int> playbackState{0};
  std::string errorMessage;
};

const char* stateName(const int state) {
  switch (static_cast<coral::Player::State>(state)) {
    case coral::Player::State::STATE_IDLE: return "IDLE";
    case coral::Player::State::STATE_BUFFERING: return "BUFFERING";
    case coral::Player::State::STATE_READY: return "READY";
    case coral::Player::State::STATE_ENDED: return "ENDED";
    default: return "UNKNOWN";
  }
}

} // namespace

int main(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr,
        "usage: %s <m3u8|mpd url> [--frames N] [--timeout S] [--audio] [--switch-quality] [--seek S] [--drm playready --license URL] [--clearkey KID:KEY]\n",
        argv[0]);
    return 2;
  }
  const std::string url = argv[1];
  int wantedFrames = 10;
  int timeoutSeconds = 180;
  bool audioEnabled = false;
  bool switchQuality = false;
  int seekSeconds = -1;
  std::string drm;
  std::string licenseUrl;
  std::string clearKey;
  bool platformBackend = false;
  for (int i = 2; i < argc; ++i) {
    const std::string argument = argv[i];
    if (argument == "--frames" && i + 1 < argc) {
      wantedFrames = std::atoi(argv[++i]);
    } else if (argument == "--timeout" && i + 1 < argc) {
      timeoutSeconds = std::atoi(argv[++i]);
    } else if (argument == "--audio") {
      audioEnabled = true;
    } else if (argument == "--switch-quality") {
      switchQuality = true;
    } else if (argument == "--seek" && i + 1 < argc) {
      seekSeconds = std::atoi(argv[++i]);
    } else if (argument == "--drm" && i + 1 < argc) {
      drm = argv[++i];
    } else if (argument == "--license" && i + 1 < argc) {
      licenseUrl = argv[++i];
    } else if (argument == "--clearkey" && i + 1 < argc) {
      clearKey = argv[++i];
    } else if (argument == "--platform-backend") {
      platformBackend = true;
    }
  }

  std::shared_ptr<coral::DrmSessionManager> drmManager;
#if defined(_WIN32)
  if (drm == "playready") {
    if (licenseUrl.empty()) {
      std::fprintf(stderr, "error: --drm playready needs --license\n");
      return 2;
    }
    ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    auto callback = std::make_shared<coral::WinHttpDrmLicenseCallback>();
    callback->setDefaultUrl(licenseUrl);
    drmManager = coral::WindowsDrmSessionManager::create(
        "com.microsoft.playready", callback);
    if (drmManager == nullptr) {
      std::fprintf(stderr, "error: the PlayReady manager is unavailable\n");
      return 2;
    }
    std::fprintf(stderr, "drm: PlayReady, license %s\n", licenseUrl.c_str());
  }
#endif
  if (!clearKey.empty()) {
    const size_t separator = clearKey.find(':');
    auto decodeHex = [](const std::string& text) {
      std::vector<uint8_t> bytes;
      if (text.size() % 2 != 0) {
        return bytes;
      }
      for (size_t i = 0; i + 1 < text.size(); i += 2) {
        bytes.push_back(static_cast<uint8_t>(std::stoul(text.substr(i, 2), nullptr, 16)));
      }
      return bytes;
    };
    const auto kid = separator == std::string::npos
        ? std::vector<uint8_t>{}
        : decodeHex(clearKey.substr(0, separator));
    const auto key = separator == std::string::npos
        ? std::vector<uint8_t>{}
        : decodeHex(clearKey.substr(separator + 1));
    if (kid.size() != 16 || key.size() != 16) {
      std::fprintf(stderr, "error: --clearkey expects KID:KEY as 32 hex digits each\n");
      return 2;
    }
    std::map<std::string, std::vector<uint8_t>> keys;
    std::string kidText;
    for (const auto byte : kid) {
      static const char* hex = "0123456789abcdef";
      kidText.push_back(hex[byte >> 4]);
      kidText.push_back(hex[byte & 0x0F]);
    }
    keys[kidText] = key;
    drmManager = std::make_shared<coral::ClearKeyDrmSessionManager>(std::move(keys));
  }
  if (!drm.empty() && drmManager == nullptr) {
    std::fprintf(stderr, "error: no %s DRM manager on this platform\n", drm.c_str());
    return 2;
  }

  const coral::StreamingUrlType sourceType = coral::classifyStreamingUrl(url);
  std::shared_ptr<coral::MediaSourceFactory> factory;
#if defined(CORAL_ENABLE_HLS)
  if (sourceType == coral::StreamingUrlType::kHls) {
    factory = std::make_shared<coral::HlsMediaSourceFactory>(nullptr, 0, drmManager);
  }
#endif
#if defined(CORAL_ENABLE_DASH)
  if (sourceType == coral::StreamingUrlType::kDash) {
    factory = std::make_shared<coral::DashMediaSourceFactory>(nullptr, 0, drmManager);
  }
#endif
#if defined(CORAL_ENABLE_SMOOTHSTREAMING)
  if (sourceType == coral::StreamingUrlType::kSmoothStreaming) {
    factory = std::make_shared<coral::SmoothStreamingMediaSourceFactory>(nullptr, drmManager);
  }
#endif
  if (factory == nullptr) {
    // Plain files use the progressive source; this keeps the probe useful for a local baseline.
    factory = std::make_shared<coral::ProgressiveMediaSourceFactory>(nullptr, drmManager);
  }

  std::unique_ptr<coral::LivePlayer> player;
  if (platformBackend) {
    HWND probeWindow = CreateWindowExW(0, L"STATIC", L"Coral media probe", WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT, 1280, 720, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (probeWindow != nullptr) {
      ShowWindow(probeWindow, SW_SHOW);
    }
    player = coral::LivePlayer::create(coral::MediaItem::fromUrl(url),
        coral::LivePlayer::Configuration{.audioEnabled = audioEnabled},
        coral::CreateWindowsPlaybackBackend());
    if (player != nullptr && probeWindow != nullptr) {
      player->setOutputSurface(coral::CreateWin32WindowSurface(probeWindow));
    }
  } else {
    player = coral::LivePlayer::create(coral::MediaItem::fromUrl(url),
        coral::LivePlayer::Configuration{.audioEnabled = audioEnabled}, factory);
  }
  if (player == nullptr) {
    std::fprintf(stderr, "error: the player could not be created\n");
    return 1;
  }

  auto sink = std::make_shared<CountingSink>();
  auto input = coral::VideoFrameInputNode::create(2, 2, 8);
  coral::VideoEffectInput effectInput;
  effectInput.inputNode = input;
  effectInput.frameSink = sink;
  player->enableVideoEffectPipeline(nullptr, effectInput);

  auto listener = std::make_shared<Listener>();
  player->addListener(listener);

  std::printf("url: %s\n", url.c_str());
  const char* typeName = "PROGRESSIVE";
  switch (sourceType) {
    case coral::StreamingUrlType::kHls: typeName = "HLS"; break;
    case coral::StreamingUrlType::kDash: typeName = "DASH"; break;
    case coral::StreamingUrlType::kSmoothStreaming: typeName = "SMOOTHSTREAMING"; break;
    default: break;
  }
  std::printf("type: %s\n", typeName);
  std::fflush(stdout);
  player->prepare();

  const auto readyDeadline = std::chrono::steady_clock::now() +
      std::chrono::seconds(timeoutSeconds);
  while (std::chrono::steady_clock::now() < readyDeadline && !listener->error.load() &&
         listener->playbackState.load() != static_cast<int>(coral::Player::State::STATE_READY)) {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  const int state = listener->playbackState.load();
  std::printf("state after prepare: %s\n", stateName(state));
  if (listener->error.load()) {
    std::fprintf(stderr, "error: %s\n", listener->errorMessage.c_str());
    return 1;
  }
  if (state != static_cast<int>(coral::Player::State::STATE_READY)) {
    std::fprintf(stderr, "error: the source did not reach READY within %ds\n", timeoutSeconds);
    return 1;
  }

  if (seekSeconds >= 0) {
    player->seekTo(static_cast<int64_t>(seekSeconds) * 1000000);
  }
  player->play();
  bool switched = false;
  const auto frameDeadline = std::chrono::steady_clock::now() +
      std::chrono::seconds(timeoutSeconds);
  while (std::chrono::steady_clock::now() < frameDeadline && !listener->error.load() &&
         sink->frameCount.load() < wantedFrames) {
    if (switchQuality && !switched && sink->frameCount.load() >= 50) {
      const auto tracks = player->getCurrentTracks();
      for (const auto& group : tracks.groups) {
        if (group.type == coral::TrackType::Video && !group.selected && !group.tracks.empty()) {
          player->selectTrack(group.rendererIndex, group.groupIndex, 0);
          std::printf("switched to video group %d track %d\n", group.groupIndex, 0);
          switched = true;
          break;
        }
      }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }

  const int64_t frames = sink->frameCount.load();
  std::printf("frames: %lld (wanted %d)\n", static_cast<long long>(frames), wantedFrames);
  std::printf("first position: %lldus\n", static_cast<long long>(sink->firstPositionUs.load()));
  std::printf("last position: %lldus\n", static_cast<long long>(sink->lastPositionUs.load()));
  std::printf("decoded size: %dx%d (format %dx%d)\n", sink->frameWidth.load(),
      sink->frameHeight.load(), sink->width.load(), sink->height.load());
  if (listener->error.load()) {
    std::fprintf(stderr, "error: %s\n", listener->errorMessage.c_str());
    return 1;
  }
  if (frames < wantedFrames) {
    std::fprintf(stderr, "error: only %lld of %d frames arrived\n",
        static_cast<long long>(frames), wantedFrames);
    return 1;
  }
  player->release();
  return 0;
}
