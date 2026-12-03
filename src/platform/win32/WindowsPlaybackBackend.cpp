#include <coral/playback/win32/WindowsPlaybackBackend.h>

#include <coral/playback/Player.h>
#include <coral/playback/VideoFrameSink.h>
#include <coral/playback/win32/Win32WindowSurface.h>

#include <coral/codec/HardwareVideo.h>
#include <coral/codec/MediaCodec.h>
#include <coral/media/PixelBuffer.h>

#include "WindowsMediaEngineExtension.h"
#include "WindowsMediaEngineThread.h"
#include "WindowsContentProtectionManager.h"
#include "WindowsSampleSource.h"
#include "WindowsTrustedMediaSource.h"
#include <coral/drm/win/WinHttpDrmLicenseCallback.h>
#include <coral/drm/win/WindowsCdmProxy.h>
#include <coral/drm/win/WindowsContentDecryptionModule.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dxgi.h>
#include <fstream>
#include <iterator>
#include <cstdlib>

#include <mfmediaengine.h>
#include <atomic>
#include <cstdio>
#include <memory>
#include <vector>

#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using Microsoft::WRL::ClassicCom;
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Make;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;

namespace coral {
namespace {

std::wstring toWide(const std::string& value) {
  if (value.empty()) {
    return {};
  }
  const int size = MultiByteToWideChar(CP_UTF8, 0, value.c_str(), -1, nullptr, 0);
  std::wstring result(static_cast<size_t>(size), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, value.c_str(), -1, result.data(), size);
  if (!result.empty() && result.back() == L'\0') {
    result.pop_back();
  }
  return result;
}

bool isLocalMp4(const std::string& url) {
  const auto dot = url.find_last_of('.');
  if (dot == std::string::npos) {
    return false;
  }
  std::string extension = url.substr(dot + 1);
  std::transform(extension.begin(), extension.end(), extension.begin(),
      [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return extension == "mp4" || extension == "m4v" || extension == "mov";
}

class ContentProtectionManager final
    : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IMFContentProtectionManager,
          IMFAsyncCallback> {
public:
  HRESULT STDMETHODCALLTYPE BeginEnableContent(IMFActivate* enablerActivate,
      IMFTopology* topology, IMFAsyncCallback* callback, IUnknown* state) override {
    static_cast<void>(topology);
    if (enablerActivate == nullptr || callback == nullptr) {
      return E_INVALIDARG;
    }
    if (result_ != nullptr) {
      return E_FAIL;
    }
    if (FAILED(MFCreateAsyncResult(nullptr, callback, state, &result_))) {
      return E_FAIL;
    }
    if (FAILED(enablerActivate->ActivateObject(IID_PPV_ARGS(&enabler_)))) {
      return MF_E_NO_CONTENT_PROTECTION_MANAGER;
    }
    if (FAILED(enabler_.As(&events_))) {
      return E_NOINTERFACE;
    }
    if (FAILED(events_->BeginGetEvent(this, nullptr))) {
      return E_FAIL;
    }
    BOOL automatic = FALSE;
    if (SUCCEEDED(enabler_->IsAutomaticSupported(&automatic)) && automatic) {
      return enabler_->AutomaticEnable();
    }
    // Non-silent enablement needs a browser/license UI. Report failure rather than
    // pretending the content is enabled; the player surfaces the state error.
    complete(E_FAIL);
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE EndEnableContent(IMFAsyncResult* result) override {
    static_cast<void>(result);
    const HRESULT status = status_;
    result_.Reset();
    events_.Reset();
    enabler_.Reset();
    status_ = E_FAIL;
    return status;
  }

  HRESULT STDMETHODCALLTYPE GetParameters(DWORD* flags, DWORD* queue) override {
    if (flags != nullptr) {
      *flags = 0;
    }
    if (queue != nullptr) {
      *queue = MFASYNC_CALLBACK_QUEUE_MULTITHREADED;
    }
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE Invoke(IMFAsyncResult* result) override {
    static_cast<void>(result);
    if (events_ == nullptr) {
      return S_OK;
    }
    ComPtr<IMFMediaEvent> event;
    if (FAILED(events_->EndGetEvent(result, &event))) {
      complete(E_FAIL);
      return S_OK;
    }
    MediaEventType type = MEUnknown;
    event->GetType(&type);
    HRESULT status = S_OK;
    event->GetStatus(&status);
    if (type == MEEnablerCompleted) {
      complete(status);
    } else if (type == MEEnablerProgress) {
      events_->BeginGetEvent(this, nullptr);
    } else {
      events_->BeginGetEvent(this, nullptr);
    }
    return S_OK;
  }

private:
  void complete(HRESULT status) {
    status_ = status;
    if (result_ != nullptr) {
      result_->SetStatus(status);
      MFInvokeCallback(result_.Get());
    }
  }

  ComPtr<IMFContentEnabler> enabler_;
  ComPtr<IMFMediaEventGenerator> events_;
  ComPtr<IMFAsyncResult> result_;
  HRESULT status_ = E_FAIL;
};
class PmpPlayer : public Player {
public:
  PmpPlayer(std::shared_ptr<MediaItem> mediaItem, bool audioEnabled, bool videoEnabled)
      : items_{std::move(mediaItem)}, audioEnabled_(audioEnabled), videoEnabled_(videoEnabled) {
  }

  ~PmpPlayer() override { release(); }

  void setOutputSurface(const std::shared_ptr<VideoSurface>& surface) override {
    if (surface != nullptr) {
      window_ = reinterpret_cast<HWND>(surface->getInstance());
    }
  }

  void setVideoScalingMode(int mode) override { static_cast<void>(mode); }

  const std::string& getPlaybackErrorMessage() const override { return errorMessage_; }

  void setMediaItem(const std::shared_ptr<MediaItem>& mediaItem) override {
    if (mediaItem == nullptr) {
      return;
    }
    items_.clear();
    items_.push_back(mediaItem);
    currentItem_ = 0;
  }

  void prepare() override {
    if (session_ != nullptr || items_.empty()) {
      return;
    }
    ensureWindow();
    if (window_ == nullptr || !openSource()) {
      state_ = State::STATE_IDLE;
      return;
    }
    state_ = State::STATE_BUFFERING;
  }

  const State& getPlaybackState() const override { return state_; }
  bool isPlaying() const override { return state_ == State::STATE_READY && playWhenReady_; }

  void play() override {
    setPlayWhenReady(true);
    if (session_ == nullptr) {
      prepare();
    }
    if (session_ != nullptr) {
      PROPVARIANT position;
      InitPropVariantFromInt64(0, &position);
      session_->Start(nullptr, &position);
      PropVariantClear(&position);
      state_ = State::STATE_BUFFERING;
    }
  }

  void pause() override {
    setPlayWhenReady(false);
    if (session_ != nullptr) {
      session_->Pause();
    }
  }

  void stop() override {
    setPlayWhenReady(false);
    if (session_ != nullptr) {
      session_->Stop();
    }
  }

  void release() override {
    stop_ = true;
    if (session_ != nullptr) {
      session_->Shutdown();
    }
    if (eventThread_.joinable()) {
      eventThread_.join();
    }
    if (window_ != nullptr) {
      DestroyWindow(window_);
      window_ = nullptr;
    }
    session_.Reset();
    source_.Reset();
    topology_.Reset();
  }

  void setPlayWhenReady(bool playWhenReady) override {
    if (playWhenReady_ == playWhenReady) {
      return;
    }
    playWhenReady_ = playWhenReady;
    for (const auto& listener : listeners_) {
      listener->onPlayWhenReadyChanged(playWhenReady);
    }
  }

  bool getPlayWhenReady() const override { return playWhenReady_; }

  void setRepeatMode(RepeatMode mode) override { repeatMode_ = mode; }
  const RepeatMode& getRepeatMode() const override { return repeatMode_; }
  bool isLoading() const override { return state_ == State::STATE_BUFFERING; }

  void seekTo(int64_t positionUs) override {
    positionUs_ = positionUs;
    if (session_ != nullptr) {
      PROPVARIANT position;
      InitPropVariantFromInt64(positionUs / 10, &position);
      session_->Start(nullptr, &position);
      PropVariantClear(&position);
    }
  }

  void seekToDefaultPosition() override { seekTo(0); }

  void setPlaybackParameters(const Parameters& parameters) override { parameters_ = parameters; }
  const Parameters& getPlaybackParameters() const override { return parameters_; }

  int64_t getCurrentPositionUs() const override {
    if (session_ != nullptr) {
      ComPtr<IMFClock> clock;
      if (SUCCEEDED(session_->GetClock(&clock)) && clock != nullptr) {
        ComPtr<IMFPresentationClock> presentationClock;
        if (SUCCEEDED(clock.As(&presentationClock)) && presentationClock != nullptr) {
          MFTIME time = 0;
          if (SUCCEEDED(presentationClock->GetTime(&time))) {
            return static_cast<int64_t>(time / 10);
          }
        }
      }
    }
    return positionUs_;
  }
  int64_t getDurationUs() const override { return durationUs_; }
  float getVolume() const override { return volume_; }
  void setVolume(const Volume& volume) override { volume_ = volume.value(); }
  int getVideoWidth() const override { return 0; }
  int getVideoHeight() const override { return 0; }

  void addListener(const std::shared_ptr<EventListener>& listener) override {
    if (listener != nullptr) {
      listeners_.push_back(listener);
    }
  }

  void removeListener(const std::shared_ptr<EventListener>& listener) override {
    listeners_.erase(std::remove(listeners_.begin(), listeners_.end(), listener), listeners_.end());
  }

  void addAnalyticsListener(const std::shared_ptr<AnalyticsListener>&) override {}
  void removeAnalyticsListener(const std::shared_ptr<AnalyticsListener>&) override {}

  void addMediaSourceEventListener(const std::shared_ptr<MediaSourceEventListener>&) override {}
  void removeMediaSourceEventListener(const std::shared_ptr<MediaSourceEventListener>&) override {}

  int getMediaItemCount() const override { return static_cast<int>(items_.size()); }

  const std::shared_ptr<MediaItem>& getMediaItemAt(int index) const override {
    static const std::shared_ptr<MediaItem> empty;
    if (index < 0 || static_cast<size_t>(index) >= items_.size()) {
      return empty;
    }
    return items_[static_cast<size_t>(index)];
  }

  void addMediaItems(int index, const std::vector<std::shared_ptr<MediaItem>>& mediaItems) override {
    static_cast<void>(index);
    static_cast<void>(mediaItems);
  }

  void removeMediaItems(int fromIndex, int toIndex) override {
    static_cast<void>(fromIndex);
    static_cast<void>(toIndex);
  }
  void moveMediaItems(int fromIndex, int toIndex, int newIndex) override {
    static_cast<void>(fromIndex);
    static_cast<void>(toIndex);
    static_cast<void>(newIndex);
  }
  void clearMediaItems() override { items_.clear(); }

protected:
  void ensureWindow() {
    if (window_ != nullptr) {
      return;
    }
    static const wchar_t kClassName[] = L"CoralPmpPlayerWindow";
    static std::once_flag registerOnce;
    std::call_once(registerOnce, [] {
      WNDCLASSW windowClass{};
      windowClass.lpfnWndProc = DefWindowProcW;
      windowClass.hInstance = GetModuleHandleW(nullptr);
      windowClass.lpszClassName = kClassName;
      RegisterClassW(&windowClass);
    });
    window_ = CreateWindowExW(0, kClassName, L"Coral PMP", WS_OVERLAPPEDWINDOW,
        0, 0, 640, 360, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
  }

  bool openSource() {
    const std::wstring url = toWide(items_[currentItem_]->getUrl());
    if (url.empty()) {
      return false;
    }
    if (FAILED(MFStartup(MF_VERSION))) {
      return false;
    }
    ComPtr<IMFSourceResolver> resolver;
    if (FAILED(MFCreateSourceResolver(&resolver))) {
      return false;
    }
    MF_OBJECT_TYPE objectType = MF_OBJECT_INVALID;
    ComPtr<IUnknown> unknown;
    if (FAILED(resolver->CreateObjectFromURL(url.c_str(), MF_RESOLUTION_MEDIASOURCE,
            nullptr, &objectType, &unknown))) {
      return false;
    }
    if (FAILED(unknown.As(&source_))) {
      return false;
    }
    ComPtr<IMFPresentationDescriptor> descriptor;
    if (FAILED(source_->CreatePresentationDescriptor(&descriptor))) {
      return false;
    }
    UINT64 duration = 0;
    if (SUCCEEDED(descriptor->GetUINT64(MF_PD_DURATION, &duration))) {
      durationUs_ = static_cast<int64_t>(duration / 10);
    }
    if (!buildTopology(descriptor.Get())) {
      return false;
    }
    ComPtr<IMFAttributes> attributes;
    MFCreateAttributes(&attributes, 2);
    ComPtr<ContentProtectionManager> manager = Make<ContentProtectionManager>();
    manager.As(&contentProtectionManager_);
    if (contentProtectionManager_ != nullptr) {
      attributes->SetUnknown(MF_SESSION_CONTENT_PROTECTION_MANAGER,
          contentProtectionManager_.Get());
    }
    ComPtr<IMFActivate> enabler;
    if (FAILED(MFCreatePMPMediaSession(0, attributes.Get(), &session_,
            &enabler))) {
      return false;
    }
    if (FAILED(session_->SetTopology(0, topology_.Get()))) {
      return false;
    }
    eventThread_ = std::thread([this] { eventLoop(); });
    return true;
  }

  bool buildTopology(IMFPresentationDescriptor* descriptor) {
    if (FAILED(MFCreateTopology(&topology_))) {
      return false;
    }
    DWORD count = 0;
    if (FAILED(descriptor->GetStreamDescriptorCount(&count))) {
      return false;
    }
    for (DWORD i = 0; i < count; ++i) {
      BOOL selected = FALSE;
      ComPtr<IMFStreamDescriptor> stream;
      if (FAILED(descriptor->GetStreamDescriptorByIndex(i, &selected, &stream)) || !selected) {
        continue;
      }
      ComPtr<IMFMediaTypeHandler> handler;
      if (FAILED(stream->GetMediaTypeHandler(&handler))) {
        continue;
      }
      GUID major = GUID_NULL;
      if (FAILED(handler->GetMajorType(&major))) {
        continue;
      }
      const bool video = IsEqualGUID(major, MFMediaType_Video) != 0;
      const bool audio = IsEqualGUID(major, MFMediaType_Audio) != 0;
      if ((video && !videoEnabled_) || (audio && !audioEnabled_)) {
        continue;
      }
      ComPtr<IMFTopologyNode> sourceNode;
      if (FAILED(MFCreateTopologyNode(MF_TOPOLOGY_SOURCESTREAM_NODE, &sourceNode))) {
        return false;
      }
      sourceNode->SetUnknown(MF_TOPONODE_SOURCE, source_.Get());
      sourceNode->SetUnknown(MF_TOPONODE_PRESENTATION_DESCRIPTOR, descriptor);
      sourceNode->SetUnknown(MF_TOPONODE_STREAM_DESCRIPTOR, stream.Get());
      topology_->AddNode(sourceNode.Get());

      ComPtr<IMFActivate> outputActivate;
      if (video) {
        if (FAILED(MFCreateVideoRendererActivate(window_, &outputActivate))) {
          return false;
        }
      } else {
        if (FAILED(MFCreateAudioRendererActivate(&outputActivate))) {
          return false;
        }
      }
      ComPtr<IMFTopologyNode> outputNode;
      if (FAILED(MFCreateTopologyNode(MF_TOPOLOGY_OUTPUT_NODE, &outputNode))) {
        return false;
      }
      outputNode->SetObject(outputActivate.Get());
      topology_->AddNode(outputNode.Get());
      sourceNode->ConnectOutput(0, outputNode.Get(), 0);
    }
    return true;
  }

  void eventLoop() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    while (!stop_) {
      ComPtr<IMFMediaEvent> event;
      if (FAILED(session_->GetEvent(0, &event))) {
        break;
      }
      MediaEventType type = MEUnknown;
      event->GetType(&type);
      switch (type) {
        case MESessionStarted:
          setState(State::STATE_READY);
          break;
        case MESessionPaused:
          setState(State::STATE_READY);
          break;
        case MESessionStopped:
          setState(State::STATE_IDLE);
          break;
        case MESessionEnded:
          setState(State::STATE_ENDED);
          break;
        case MEError: {
          HRESULT status = S_OK;
          event->GetStatus(&status);
          errorMessage_ = "Media Foundation error 0x" +
              std::to_string(static_cast<unsigned long>(status));
          setState(State::STATE_IDLE);
          break;
        }
        case MESessionTopologyStatus: {
          UINT32 status = 0;
          event->GetUINT32(MF_EVENT_TOPOLOGY_STATUS, &status);
          if (status == MF_TOPOSTATUS_READY) {
            setState(State::STATE_READY);
          }
          break;
        }
        default:
          break;
      }
    }
    CoUninitialize();
  }

  void setState(State state) {
    if (state_ == state) {
      return;
    }
    state_ = state;
    for (const auto& listener : listeners_) {
      listener->onPlaybackStateChanged(state_);
    }
  }

  std::vector<std::shared_ptr<MediaItem>> items_;
  size_t currentItem_ = 0;
  std::vector<std::shared_ptr<EventListener>> listeners_;
  State state_ = State::STATE_IDLE;
  bool playWhenReady_ = false;
  RepeatMode repeatMode_ = RepeatMode::REPEAT_MODE_OFF;
  Parameters parameters_;
  float volume_ = 1.0f;
  int64_t positionUs_ = 0;
  int64_t durationUs_ = 0;
  bool audioEnabled_;
  bool videoEnabled_;
  HWND window_ = nullptr;
  ComPtr<IMFMediaSource> source_;
  ComPtr<IMFTopology> topology_;
  ComPtr<IMFMediaSession> session_;
  ComPtr<IMFContentProtectionManager> contentProtectionManager_;
  std::string errorMessage_;
  std::thread eventThread_;
  std::atomic<bool> stop_{false};
};

std::vector<uint8_t> readPsshBox(const std::string& path) {
  std::ifstream input(path, std::ios::binary);
  std::vector<char> bytes((std::istreambuf_iterator<char>(input)), {});
  for (size_t pos = 4; pos + 4 <= bytes.size(); ++pos) {
    if (std::string(bytes.data() + pos, 4) != "pssh") continue;
    const size_t box = pos - 4;
    const uint32_t size = static_cast<uint8_t>(bytes[box]) << 24 |
                          static_cast<uint8_t>(bytes[box + 1]) << 16 |
                          static_cast<uint8_t>(bytes[box + 2]) << 8 |
                          static_cast<uint8_t>(bytes[box + 3]);
    if (size >= 8 && box + size <= bytes.size()) {
      return {bytes.begin() + box, bytes.begin() + box + size};
    }
  }
  return {};
}
class MediaEnginePixelBuffer final : public HardwarePixelBuffer {
public:
  MediaEnginePixelBuffer(ID3D11Texture2D* texture, int width, int height)
      : texture_(texture), width_(width), height_(height) {
    if (texture_ != nullptr) texture_->AddRef();
  }
  ~MediaEnginePixelBuffer() override {
    if (texture_ != nullptr) texture_->Release();
  }
  void release() override {}
  [[nodiscard]] PixelFormat getFormat() const override { return PixelFormat::kFormatBGRA; }
  [[nodiscard]] int width() const override { return width_; }
  [[nodiscard]] int height() const override { return height_; }
  [[nodiscard]] void* getNativeTexture() const override { return texture_; }
  [[nodiscard]] uint32_t getSubresource() const override { return 0; }
  [[nodiscard]] TextureFormat getTextureFormat() const override { return TextureFormat::kRgba; }

private:
  ID3D11Texture2D* texture_ = nullptr;
  int width_ = 0;
  int height_ = 0;
};

class MediaEnginePlayer;

class MediaEngineNotify final
    : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IMFMediaEngineNotify> {
public:
  explicit MediaEngineNotify(MediaEnginePlayer& owner) noexcept : owner_(owner) {}
  HRESULT STDMETHODCALLTYPE EventNotify(DWORD event, DWORD_PTR p1, DWORD p2) override;
private:
  MediaEnginePlayer& owner_;
};

class MediaEnginePlayer final : public PmpPlayer {
public:
  MediaEnginePlayer(std::shared_ptr<MediaItem> item, bool audio, bool video,
      bool manifestMode = false)
      : PmpPlayer(std::move(item), audio, video), manifestMode_(manifestMode) {}
  ~MediaEnginePlayer() override { release(); }

  void setVideoFrameSink(const std::shared_ptr<VideoFrameSink>& sink) override {
    std::lock_guard<std::mutex> lock(frameSinkMutex_);
    frameSink_ = sink;
  }

  void prepare() override {
    if (looper_ != nullptr) return;
    looper_ = std::make_unique<WindowsMediaEngineThread>();
    looper_->SetTimerCallback([this] {
      if (engine_ != nullptr) {
        position_ = stopped_ ? 0 : static_cast<int64_t>(engine_->GetCurrentTime() * 1'000'000.0);
        const double seconds = engine_->GetDuration();
        if (std::isfinite(seconds) && seconds > 0.0) {
          duration_ = static_cast<int64_t>(seconds * 1'000'000.0);
        }
        SubmitFrame();
      }
    });
    state_ = State::STATE_BUFFERING;
    looper_->Post([this] { initialize(); });
  }
  void play() override {
    stopped_ = false;
    setPlayWhenReady(true);
    if (looper_ == nullptr) prepare();
    if (looper_ != nullptr) looper_->Post([this] {
      if (engine_) {
        engine_->SetPlaybackRate(1.0);
        engine_->Play();
      }
    });
  }
  void pause() override {
    setPlayWhenReady(false);
    if (looper_) looper_->Post([this] { if (engine_) engine_->Pause(); });
  }
  void stop() override {
    stopped_ = true;
    position_ = 0;
    setPlayWhenReady(false);
    if (looper_) looper_->Post([this] { if (engine_) { engine_->Pause(); engine_->SetCurrentTime(0.0); } });
    state_ = State::STATE_IDLE;
  }
  void seekTo(int64_t position) override {
    position_ = position;
    if (looper_) looper_->Post([this, position] { if (engine_) engine_->SetCurrentTime(static_cast<double>(position) / 1'000'000.0); });
  }
  int64_t getCurrentPositionUs() const override { return position_; }
  int64_t getDurationUs() const override { return duration_; }
  bool isPlaying() const override { return playing_; }
  bool isLoading() const override { return state_ == State::STATE_BUFFERING; }

  void release() override {
    if (looper_ != nullptr) {
      looper_->SetTimerCallback(nullptr);
      looper_->Invoke([this] { teardown(); });
      looper_->Shutdown();
      looper_.reset();
    }
    PmpPlayer::release();
  }

private:
  friend class MediaEngineNotify;
  void initialize() {
    const std::string path = items_[currentItem_]->getUrl();
    if (!manifestMode_) {
      pssh_ = readPsshBox(path);
    }
    const char* licenseUrl = std::getenv("CORAL_PLAYREADY_LICENSE_URL");
    const bool protectedMedia = !manifestMode_ && !pssh_.empty() && licenseUrl != nullptr;
    protectedMedia_ = protectedMedia;
    ComPtr<IUnknown> sourceUnknown;
    if (!manifestMode_ && protectedMedia) {
      auto callback = std::make_shared<WinHttpDrmLicenseCallback>();
      callback->setDefaultUrl(licenseUrl);
      auto manager = WindowsDrmSessionManager::create("com.microsoft.playready", callback);
      if (manager == nullptr) {
        errorMessage_ = "Windows DRM: the PlayReady CDM factory is unavailable";
        return;
      }
      DrmInitData initData;
      DrmSchemeInitData scheme;
      scheme.type = "urn:uuid:9a04f079-9840-4286-ab92-e65be0885f95";
      scheme.data = pssh_;
      initData.add(std::move(scheme));
      drmSession_ = manager->acquireSession(initData);
      if (drmSession_ == nullptr || drmSession_->getState() != DrmSession::State::kLoaded) {
        errorMessage_ = "Windows DRM: " + (drmSession_ != nullptr
                ? drmSession_->getError()
                : std::string("the session could not be created"));
        return;
      }
      auto config = std::dynamic_pointer_cast<WindowsCryptoConfig>(drmSession_->getCryptoConfig());
      if (config == nullptr) {
        errorMessage_ = "Windows DRM: the session exposes no CDM configuration";
        return;
      }
      proxy_ = std::make_unique<WindowsCdmProxy>(config->module, config->trustedInput);
      cpm_ = Make<WindowsContentProtectionManager>();
      const bool cpmReady = cpm_ != nullptr &&
          SUCCEEDED(cpm_->RuntimeClassInitialize()) &&
          SUCCEEDED(cpm_->SetCdmProxy(proxy_.get()));
      if (!cpmReady) {
        proxy_.reset();
        cpm_.Reset();
      }
      if (proxy_ == nullptr) {
        errorMessage_ = "Media Engine protected playback: no CDM proxy";
        return;
      }
      const std::wstring url = toWide(path);
      ComPtr<IMFSourceResolver> resolver;
      if (FAILED(MFCreateSourceResolver(&resolver))) return;
      MF_OBJECT_TYPE type = MF_OBJECT_INVALID;
      ComPtr<IUnknown> nativeUnknown;
      if (FAILED(resolver->CreateObjectFromURL(url.c_str(), MF_RESOLUTION_MEDIASOURCE, nullptr,
              &type, &nativeUnknown))) return;
      ComPtr<IMFMediaSource> nativeSource;
      if (FAILED(nativeUnknown.As(&nativeSource))) return;
      ComPtr<IMFPresentationDescriptor> presentation;
      if (SUCCEEDED(nativeSource->CreatePresentationDescriptor(&presentation))) {
        UINT64 duration100ns = 0;
        if (SUCCEEDED(presentation->GetUINT64(MF_PD_DURATION, &duration100ns))) {
          duration_ = static_cast<int64_t>(duration100ns / 10);
        }
      }
      trustedSource_ = Make<WindowsTrustedMediaSource>(nativeSource.Get(), proxy_.get(), pssh_);
      trustedSource_.As(&sourceUnknown);
    } else if (manifestMode_) {
      ComPtr<IMFSourceResolver> manifestResolver;
      MF_OBJECT_TYPE manifestType = MF_OBJECT_INVALID;
      if (SUCCEEDED(MFCreateSourceResolver(&manifestResolver)) &&
          SUCCEEDED(manifestResolver->CreateObjectFromURL(toWide(path).c_str(),
              MF_RESOLUTION_MEDIASOURCE, nullptr, &manifestType, &sourceUnknown))) {
        // The resolver may return a full adaptive source for a Smooth manifest.
      }
    } else {
      auto source = Make<WindowsSampleSource>();
      if (FAILED(source->Initialize(path))) return;
      source.As(&sourceUnknown);
    }
    if (protectedMedia) {
      ensureWindow();
      if (window_ == nullptr) {
        errorMessage_ = "Media Engine protected playback: no OPM window";
        return;
      }
    }
    if (sourceUnknown != nullptr) {
      extension_ = Make<WindowsMediaEngineExtension>();
      if (FAILED(extension_->SetMediaSource(sourceUnknown.Get()))) return;
    }
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT,
            nullptr, 0, D3D11_SDK_VERSION, &device_, &level, nullptr))) return;
    UINT token = 0;
    MFCreateDXGIDeviceManager(&token, &deviceManager_);
    deviceManager_->ResetDevice(device_.Get(), token);
    if (protectedMedia) {
      ComPtr<IDXGIDevice> dxgiDevice;
      if (FAILED(device_.As(&dxgiDevice)) ||
          FAILED(DCompositionCreateDevice(dxgiDevice.Get(), IID_PPV_ARGS(&dcompDevice_))) ||
          FAILED(dcompDevice_->CreateTargetForHwnd(window_, TRUE, &dcompTarget_)) ||
          FAILED(dcompDevice_->CreateVisual(&dcompVisual_)) ||
          FAILED(dcompTarget_->SetRoot(dcompVisual_.Get())) ||
          FAILED(dcompDevice_->Commit())) {
        errorMessage_ = "Media Engine protected playback: DirectComposition setup failed";
        return;
      }
    }
    notify_ = Make<MediaEngineNotify>(*this);
    ComPtr<IMFAttributes> attributes;
    MFCreateAttributes(&attributes, 5);
    attributes->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, notify_.Get());
    if (extension_ != nullptr) {
      attributes->SetUnknown(MF_MEDIA_ENGINE_EXTENSION, extension_.Get());
    }
    attributes->SetUnknown(MF_MEDIA_ENGINE_DXGI_MANAGER, deviceManager_.Get());
    attributes->SetUINT32(MF_MEDIA_ENGINE_VIDEO_OUTPUT_FORMAT, DXGI_FORMAT_B8G8R8A8_UNORM);
    if (manifestMode_) {
      if (window_ != nullptr) {
        attributes->SetUINT64(MF_MEDIA_ENGINE_PLAYBACK_HWND,
            reinterpret_cast<UINT64>(window_));
      }
    }
    if (protectedMedia) {
      attributes->SetUINT32(MF_MEDIA_ENGINE_CONTENT_PROTECTION_FLAGS,
          MF_MEDIA_ENGINE_ENABLE_PROTECTED_CONTENT);
      attributes->SetUINT64(MF_MEDIA_ENGINE_OPM_HWND, reinterpret_cast<UINT64>(window_));
    }
    ComPtr<IMFMediaEngineClassFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(&factory)))) return;
    if (FAILED(factory->CreateInstance(0, attributes.Get(), &engine_))) return;
    if (protectedMedia) {
      ComPtr<IMFMediaEngineProtectedContent> protectedEngine;
      if (SUCCEEDED(engine_.As(&protectedEngine)) && cpm_ != nullptr) {
        protectedEngine->SetOPMWindow(window_);
        protectedEngine->SetContentProtectionManager(cpm_.Get());
      } else {
        errorMessage_ = "Media Engine protected playback: no protected engine";
        return;
      }
      ComPtr<IMFMediaEngineEx> extended;
      if (FAILED(engine_.As(&extended)) || extended == nullptr ||
          FAILED(extended->EnableWindowlessSwapchainMode(TRUE))) {
        errorMessage_ = "Media Engine protected playback: swap-chain mode failed";
        return;
      }
    }
    // Frame-server mode: video frames are pulled with OnVideoStreamTick and
    // TransferVideoFrame, so windowless swap-chain mode must stay off.
    const std::wstring sourceUrl = extension_ != nullptr
        ? std::wstring(L"MFRendererSrc")
        : toWide(path);
    BSTR url = SysAllocString(sourceUrl.c_str());
    if (url != nullptr) {
      engine_->SetSource(url);
      SysFreeString(url);
      engine_->Load();
    }
  }
  void teardown() {
    if (engine_) { engine_->Shutdown(); engine_.Reset(); }
    if (extension_) { extension_->Shutdown(); extension_.Reset(); }
    if (cpm_) { cpm_->Shutdown(); cpm_.Reset(); }
    trustedSource_.Reset();
    proxy_.reset();
    drmSession_.reset();
    notify_.Reset();
    deviceManager_.Reset();
    transferTextures_.clear();
    transferTextureIndex_ = 0;
    transferWidth_ = 0;
    transferHeight_ = 0;
    device_.Reset();
    dcompSurface_.Reset();
    dcompVisual_.Reset();
    dcompTarget_.Reset();
    dcompDevice_.Reset();
    swapchainAttached_ = false;
    protectedMedia_ = false;
    {
      std::lock_guard<std::mutex> lock(frameSinkMutex_);
      frameSink_.reset();
    }
  }
  void AttachSwapchain() {
    if (swapchainAttached_ || engine_ == nullptr || dcompDevice_ == nullptr ||
        dcompVisual_ == nullptr) {
      return;
    }
    ComPtr<IMFMediaEngineEx> extended;
    if (FAILED(engine_.As(&extended)) || extended == nullptr) {
      return;
    }
    DWORD width = 0;
    DWORD height = 0;
    if (SUCCEEDED(engine_->GetNativeVideoSize(&width, &height)) && width > 0 && height > 0) {
      RECT destination{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
      extended->UpdateVideoStream(nullptr, &destination, nullptr);
    }
    HANDLE handle = INVALID_HANDLE_VALUE;
    if (FAILED(extended->GetVideoSwapchainHandle(&handle)) || handle == nullptr ||
        handle == INVALID_HANDLE_VALUE) {
      return;
    }
    ComPtr<IDCompositionSurface> surface;
    if (FAILED(dcompDevice_->CreateSurfaceFromHandle(handle, &surface))) {
      return;
    }
    if (FAILED(dcompVisual_->SetContent(surface.Get())) ||
        FAILED(dcompDevice_->Commit())) {
      return;
    }
    dcompSurface_ = surface;
    swapchainAttached_ = true;
  }
  void SubmitFrame() {
    if (engine_ == nullptr) return;
    if (protectedMedia_) {
      // Protected video stays in the protected path: the Media Engine renders it into its
      // windowless swap chain, which is attached to DirectComposition. TransferVideoFrame is
      // not available for protected content.
      AttachSwapchain();
      return;
    }
    LONGLONG pts = 0;
    if (engine_->OnVideoStreamTick(&pts) != S_OK) {
      return;
    }
    std::shared_ptr<VideoFrameSink> sink;
    {
      std::lock_guard<std::mutex> lock(frameSinkMutex_);
      sink = frameSink_;
    }
    if (sink == nullptr || device_ == nullptr) {
      return;
    }
    DWORD width = 0;
    DWORD height = 0;
    if (FAILED(engine_->GetNativeVideoSize(&width, &height)) || width == 0 || height == 0) {
      return;
    }
    if (transferTextures_.empty() || transferWidth_ != static_cast<int>(width) ||
        transferHeight_ != static_cast<int>(height)) {
      transferTextures_.clear();
      D3D11_TEXTURE2D_DESC desc{};
      desc.Width = width;
      desc.Height = height;
      desc.MipLevels = 1;
      desc.ArraySize = 1;
      desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      desc.SampleDesc.Count = 1;
      desc.Usage = D3D11_USAGE_DEFAULT;
      desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
      desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
      for (int index = 0; index < 3; ++index) {
        ComPtr<ID3D11Texture2D> texture;
        if (FAILED(device_->CreateTexture2D(&desc, nullptr, &texture))) {
          transferTextures_.clear();
          return;
        }
        transferTextures_.push_back(std::move(texture));
      }
      transferWidth_ = static_cast<int>(width);
      transferHeight_ = static_cast<int>(height);
      transferTextureIndex_ = 0;
    }
    ComPtr<ID3D11Texture2D> texture = transferTextures_[transferTextureIndex_];
    transferTextureIndex_ = (transferTextureIndex_ + 1) % transferTextures_.size();
    RECT destination{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
    HRESULT hr = E_FAIL;
    ComPtr<IMFMediaEngineProtectedContent> protectedEngine;
    if (cpm_ != nullptr && SUCCEEDED(engine_.As(&protectedEngine)) &&
        protectedEngine != nullptr) {
      DWORD flags = 0;
      hr = protectedEngine->TransferVideoFrame(texture.Get(), nullptr, &destination,
          nullptr, &flags);
    } else {
      hr = engine_->TransferVideoFrame(texture.Get(), nullptr, &destination, nullptr);
    }
    if (SUCCEEDED(hr)) {
      sink->submit(std::make_shared<MediaEnginePixelBuffer>(texture.Get(),
          transferWidth_, transferHeight_), pts / 10);
    }
  }
  void onEvent(DWORD event) {
    switch (event) {
      case MF_MEDIA_ENGINE_EVENT_CANPLAY:
      case MF_MEDIA_ENGINE_EVENT_PLAYING:
        playing_ = true;
        if (!stopped_) setState(State::STATE_READY);
        break;
      case MF_MEDIA_ENGINE_EVENT_PAUSE:
        playing_ = false;
        if (!stopped_) setState(State::STATE_READY);
        break;
      case MF_MEDIA_ENGINE_EVENT_ENDED:
        playing_ = false; setState(State::STATE_ENDED); break;
      case MF_MEDIA_ENGINE_EVENT_ERROR:
        playing_ = false; errorMessage_ = "Media Engine playback error";
        setState(State::STATE_IDLE); break;
      default: break;
    }
  }
  std::unique_ptr<WindowsMediaEngineThread> looper_;
  ComPtr<IMFMediaEngine> engine_;
  ComPtr<MediaEngineNotify> notify_;
  ComPtr<WindowsMediaEngineExtension> extension_;
  ComPtr<WindowsTrustedMediaSource> trustedSource_;
  ComPtr<WindowsContentProtectionManager> cpm_;
  std::unique_ptr<WindowsCdmProxy> proxy_;
  std::shared_ptr<DrmSession> drmSession_;
  std::vector<uint8_t> pssh_;
  ComPtr<ID3D11Device> device_;
  ComPtr<IMFDXGIDeviceManager> deviceManager_;
  std::mutex frameSinkMutex_;
  std::shared_ptr<VideoFrameSink> frameSink_;
  std::vector<ComPtr<ID3D11Texture2D>> transferTextures_;
  size_t transferTextureIndex_ = 0;
  int transferWidth_ = 0;
  int transferHeight_ = 0;
  bool protectedMedia_ = false;
  bool manifestMode_ = false;
  bool swapchainAttached_ = false;
  ComPtr<IDCompositionDevice> dcompDevice_;
  ComPtr<IDCompositionTarget> dcompTarget_;
  ComPtr<IDCompositionVisual> dcompVisual_;
  ComPtr<IDCompositionSurface> dcompSurface_;
  std::atomic<int64_t> position_{0};
  std::atomic<int64_t> duration_{0};
  std::atomic<bool> playing_{false};
  std::atomic<bool> stopped_{false};
};

HRESULT STDMETHODCALLTYPE MediaEngineNotify::EventNotify(DWORD event, DWORD_PTR, DWORD) {
  owner_.onEvent(event);
  return S_OK;
}
class WindowsBackend final : public PlatformPlaybackBackend {
public:
  std::unique_ptr<Player> createPlayer(const std::shared_ptr<MediaItem>& mediaItem,
      bool audioEnabled, bool videoEnabled) override {
    if (mediaItem == nullptr) {
      return nullptr;
    }
    const std::string& url = mediaItem->getUrl();
    if (!isLocalMp4(url)) {
      return nullptr;
    }
    return std::make_unique<MediaEnginePlayer>(mediaItem, audioEnabled, videoEnabled);
  }
};

} // namespace

std::shared_ptr<PlatformPlaybackBackend> CreateWindowsPlaybackBackend() {
  return std::make_shared<WindowsBackend>();
}

} // namespace coral