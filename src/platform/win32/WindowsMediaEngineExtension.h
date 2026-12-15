#ifndef CORAL_PLAYBACK_WIN32_WINDOWS_MEDIA_ENGINE_EXTENSION_H
#define CORAL_PLAYBACK_WIN32_WINDOWS_MEDIA_ENGINE_EXTENSION_H

#if defined(_WIN32)

#include <mfmediaengine.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <mutex>

namespace coral {

/** Supplies a native IMFMediaSource to IMFMediaEngine through its extension point. */
class WindowsMediaEngineExtension final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          IMFMediaEngineExtension> {
public:
  HRESULT SetMediaSource(IUnknown* source);
  void Shutdown();

  HRESULT STDMETHODCALLTYPE CanPlayType(BOOL audioOnly, BSTR mimeType,
      MF_MEDIA_ENGINE_CANPLAY* answer) override;
  HRESULT STDMETHODCALLTYPE BeginCreateObject(BSTR url, IMFByteStream* byteStream,
      MF_OBJECT_TYPE type, IUnknown** cancelCookie, IMFAsyncCallback* callback,
      IUnknown* state) override;
  HRESULT STDMETHODCALLTYPE CancelObjectCreation(IUnknown* cancelCookie) override;
  HRESULT STDMETHODCALLTYPE EndCreateObject(IMFAsyncResult* result,
      IUnknown** object) override;

private:
  std::mutex mutex_;
  Microsoft::WRL::ComPtr<IUnknown> source_;
  bool pendingCreate_ = false;
  bool shutdown_ = false;
};

} // namespace coral

#endif // _WIN32
#endif //CORAL_PLAYBACK_WIN32_WINDOWS_MEDIA_ENGINE_EXTENSION_H