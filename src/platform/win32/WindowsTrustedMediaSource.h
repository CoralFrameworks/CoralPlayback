#ifndef CORAL_PLAYBACK_WIN32_WINDOWS_TRUSTED_MEDIA_SOURCE_H
#define CORAL_PLAYBACK_WIN32_WINDOWS_TRUSTED_MEDIA_SOURCE_H

#if defined(_WIN32)

#include <coral/drm/win/WindowsCdmProxy.h>

#include <mfidl.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <cstdint>
#include <memory>
#include <set>
#include <vector>

namespace coral {

/**
 * Wraps a native IMFMediaSource and exposes the CDM proxy as IMFTrustedInput.
 *
 * <p>Media Engine asks a source for IMFTrustedInput when the media is protected. The
 * native source keeps its own streams, event queue and presentation descriptor; this
 * wrapper only forwards IMFMediaSource and answers GetInputTrustAuthority from the CDM.
 */
class WindowsTrustedMediaSource final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          IMFMediaSource, IMFTrustedInput, IMFGetService> {
public:
  WindowsTrustedMediaSource(IMFMediaSource* source, WindowsCdmProxy* proxy,
      std::vector<uint8_t> contentInitData);

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override;
  ~WindowsTrustedMediaSource() override;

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

  void ShutdownProxy();

private:
  void updateProtectionInfo(IMFPresentationDescriptor* presentationDescriptor);

  Microsoft::WRL::ComPtr<IMFMediaSource> source_;
  WindowsCdmProxy* proxy_ = nullptr;
  std::vector<uint8_t> contentInitData_;
  std::set<DWORD> protectedStreams_;
  bool hasProtectionInfo_ = false;
  DWORD streamCount_ = 0;
};

} // namespace coral

#endif // _WIN32
#endif //CORAL_PLAYBACK_WIN32_WINDOWS_TRUSTED_MEDIA_SOURCE_H