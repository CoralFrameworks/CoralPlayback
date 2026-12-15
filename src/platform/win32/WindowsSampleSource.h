#ifndef CORAL_PLAYBACK_WIN32_WINDOWS_SAMPLE_SOURCE_H
#define CORAL_PLAYBACK_WIN32_WINDOWS_SAMPLE_SOURCE_H

#if defined(_WIN32)

#include "WindowsSampleStream.h"

#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <string>
#include <vector>

namespace coral {

class WindowsSampleSource final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          IMFMediaSourceEx, IMFTrustedInput, IMFGetService, IMFRateSupport,
          IMFRateControl> {
public:
  ~WindowsSampleSource() override;
  HRESULT Initialize(const std::string& path);
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override;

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
  enum class State { Stopped, Started, Paused };
  State state_ = State::Stopped;

public:
  HRESULT STDMETHODCALLTYPE GetSourceAttributes(IMFAttributes** attributes) override;
  HRESULT STDMETHODCALLTYPE GetStreamAttributes(DWORD streamId, IMFAttributes** attributes) override;
  HRESULT STDMETHODCALLTYPE SetD3DManager(IUnknown* manager) override;
  HRESULT STDMETHODCALLTYPE GetSlowestRate(MFRATE_DIRECTION direction, BOOL thin,
      float* rate) override;
  HRESULT STDMETHODCALLTYPE GetFastestRate(MFRATE_DIRECTION direction, BOOL thin,
      float* rate) override;
  HRESULT STDMETHODCALLTYPE IsRateSupported(BOOL thin, float rate,
      float* nearestRate) override;
  HRESULT STDMETHODCALLTYPE SetRate(BOOL thin, float rate) override;
  HRESULT STDMETHODCALLTYPE GetRate(BOOL* thin, float* rate) override;

private:
  struct StreamEntry {
    Microsoft::WRL::ComPtr<WindowsSampleStream> stream;
    bool announced = false;
  };

  StreamEntry* findStream(DWORD streamId);

  Microsoft::WRL::ComPtr<IMFSourceReader> reader_;
  Microsoft::WRL::ComPtr<IMFPresentationDescriptor> descriptor_;
  Microsoft::WRL::ComPtr<IMFMediaEventQueue> events_;
  Microsoft::WRL::ComPtr<IMFAttributes> sourceAttributes_;
  Microsoft::WRL::ComPtr<IMFAttributes> streamAttributes_;
  std::vector<StreamEntry> streams_;
  float currentRate_ = 1.0f;
};

} // namespace coral

#endif // _WIN32
#endif //CORAL_PLAYBACK_WIN32_WINDOWS_SAMPLE_SOURCE_H
