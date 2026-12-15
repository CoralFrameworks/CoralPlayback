#ifndef CORAL_PLAYBACK_WIN32_WINDOWS_MEDIA_STREAM_SOURCE_H
#define CORAL_PLAYBACK_WIN32_WINDOWS_MEDIA_STREAM_SOURCE_H

#if defined(_WIN32)

#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <string>

namespace coral {

/**
 * First stage of the Chromium-style custom source: it owns an IMFSourceReader and a
 * Media Foundation event queue. Stream wrappers and per-sample delivery are added next.
 */
class WindowsMediaStreamSource final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          IMFMediaSource, IMFTrustedInput, IMFGetService> {
public:
  HRESULT RuntimeClassInitialize(const std::string& path);

  HRESULT STDMETHODCALLTYPE GetCharacteristics(DWORD* characteristics) override;
  HRESULT STDMETHODCALLTYPE CreatePresentationDescriptor(
      IMFPresentationDescriptor** presentationDescriptor) override;
  HRESULT STDMETHODCALLTYPE Start(IMFPresentationDescriptor* presentationDescriptor,
      const GUID* timeFormat, const PROPVARIANT* startPosition) override;
  HRESULT STDMETHODCALLTYPE Stop() override;
  HRESULT STDMETHODCALLTYPE Pause() override;
  HRESULT STDMETHODCALLTYPE Shutdown() override;

  HRESULT STDMETHODCALLTYPE GetEvent(DWORD flags, IMFMediaEvent** event) override;
  HRESULT STDMETHODCALLTYPE BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) override;
  HRESULT STDMETHODCALLTYPE EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) override;
  HRESULT STDMETHODCALLTYPE QueueEvent(MediaEventType type, REFGUID extendedType,
      HRESULT status, const PROPVARIANT* value) override;

  HRESULT STDMETHODCALLTYPE GetInputTrustAuthority(DWORD streamId, REFIID riid,
      IUnknown** object) override;
  HRESULT STDMETHODCALLTYPE GetService(REFGUID service, REFIID riid, LPVOID* result) override;

private:
  Microsoft::WRL::ComPtr<IMFSourceReader> reader_;
  Microsoft::WRL::ComPtr<IMFPresentationDescriptor> descriptor_;
  Microsoft::WRL::ComPtr<IMFMediaEventQueue> events_;
};

} // namespace coral

#endif // _WIN32
#endif //CORAL_PLAYBACK_WIN32_WINDOWS_MEDIA_STREAM_SOURCE_H