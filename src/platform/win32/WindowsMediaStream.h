#ifndef CORAL_PLAYBACK_WIN32_WINDOWS_MEDIA_STREAM_H
#define CORAL_PLAYBACK_WIN32_WINDOWS_MEDIA_STREAM_H

#if defined(_WIN32)

#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#include <wrl/implements.h>

namespace coral {

/** Skeleton for the per-stream wrapper; RequestSample is the next milestone. */
class WindowsMediaStream final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IMFMediaStream> {
public:
  WindowsMediaStream(DWORD streamId, IMFSourceReader* reader, IMFMediaEventQueue* events);
  ~WindowsMediaStream() override;

  HRESULT STDMETHODCALLTYPE GetMediaSource(IMFMediaSource** source) override;
  HRESULT STDMETHODCALLTYPE GetStreamDescriptor(IMFStreamDescriptor** descriptor) override;
  HRESULT STDMETHODCALLTYPE RequestSample(IUnknown* token) override;

  HRESULT STDMETHODCALLTYPE GetEvent(DWORD flags, IMFMediaEvent** event) override;
  HRESULT STDMETHODCALLTYPE BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) override;
  HRESULT STDMETHODCALLTYPE EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) override;
  HRESULT STDMETHODCALLTYPE QueueEvent(MediaEventType type, REFGUID extendedType,
      HRESULT status, const PROPVARIANT* value) override;

private:
  DWORD streamId_;
  IMFSourceReader* sourceReader_ = nullptr;
  Microsoft::WRL::ComPtr<IMFMediaEventQueue> events_;
};

} // namespace coral

#endif // _WIN32
#endif //CORAL_PLAYBACK_WIN32_WINDOWS_MEDIA_STREAM_H