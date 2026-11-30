#ifndef CORAL_PLAYBACK_WIN32_WINDOWS_SAMPLE_STREAM_H
#define CORAL_PLAYBACK_WIN32_WINDOWS_SAMPLE_STREAM_H

#if defined(_WIN32)

#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <atomic>
#include <thread>

namespace coral {

class WindowsSampleStream final : public IMFMediaStream {
public:
  WindowsSampleStream(DWORD streamId, DWORD sourceStreamIndex, IMFSourceReader* reader,
      IMFMediaSource* source, IMFStreamDescriptor* descriptor);
  ~WindowsSampleStream();

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override;
  ULONG STDMETHODCALLTYPE AddRef() override;
  ULONG STDMETHODCALLTYPE Release() override;

  HRESULT STDMETHODCALLTYPE GetMediaSource(IMFMediaSource** source) override;
  HRESULT STDMETHODCALLTYPE GetStreamDescriptor(IMFStreamDescriptor** descriptor) override;
  HRESULT STDMETHODCALLTYPE RequestSample(IUnknown* token) override;

  HRESULT STDMETHODCALLTYPE GetEvent(DWORD flags, IMFMediaEvent** event) override;
  HRESULT STDMETHODCALLTYPE BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) override;
  HRESULT STDMETHODCALLTYPE EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) override;
  HRESULT STDMETHODCALLTYPE QueueEvent(MediaEventType type, REFGUID extendedType,
      HRESULT status, const PROPVARIANT* value) override;
  HRESULT QueueStartedEvent();
  HRESULT QueueSeekedEvent();
  HRESULT QueuePausedEvent();
  HRESULT QueueStoppedEvent();
  void Shutdown();
  void ReadOneSample(IUnknown* token);
  [[nodiscard]] DWORD StreamId() const { return streamId_; }
  bool Ended() const { return ended_.load(); }
  void ResetEnded() { ended_.store(false); }

private:
  std::atomic<ULONG> refCount_{1};
  DWORD streamId_;
  DWORD sourceStreamIndex_;
  IMFSourceReader* reader_;
  Microsoft::WRL::ComPtr<IMFMediaEventQueue> events_;
  Microsoft::WRL::ComPtr<IMFMediaSource> source_;
  IMFStreamDescriptor* descriptor_ = nullptr;
  std::atomic<bool> shutdown_{false};
  std::atomic<bool> ended_{false};
};

} // namespace coral

#endif // _WIN32
#endif //CORAL_PLAYBACK_WIN32_WINDOWS_SAMPLE_STREAM_H
