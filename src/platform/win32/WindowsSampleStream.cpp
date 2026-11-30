#include "WindowsSampleStream.h"

#include <mfapi.h>
#include <mferror.h>

#include <mutex>
#include <thread>

using Microsoft::WRL::ComPtr;

namespace coral {

namespace {
std::mutex g_readMutex;
}

HRESULT STDMETHODCALLTYPE WindowsSampleStream::QueryInterface(REFIID riid, void** object) {
  if (object == nullptr) return E_POINTER;
  *object = nullptr;
  if (riid == IID_IUnknown || riid == __uuidof(IMFMediaStream) ||
      riid == __uuidof(IMFMediaEventGenerator)) {
    *object = static_cast<IMFMediaEventGenerator*>(static_cast<IMFMediaStream*>(this));
    AddRef();
    return S_OK;
  }
  return E_NOINTERFACE;
}

ULONG STDMETHODCALLTYPE WindowsSampleStream::AddRef() { return ++refCount_; }

ULONG STDMETHODCALLTYPE WindowsSampleStream::Release() {
  const ULONG count = --refCount_;
  if (count == 0) delete this;
  return count;
}

WindowsSampleStream::WindowsSampleStream(DWORD streamId, DWORD sourceStreamIndex,
    IMFSourceReader* reader, IMFMediaSource* source, IMFStreamDescriptor* descriptor)
    : streamId_(streamId), sourceStreamIndex_(sourceStreamIndex), reader_(reader),
      source_(source), descriptor_(descriptor) {
  if (reader_ != nullptr) reader_->AddRef();
  if (descriptor_ != nullptr) descriptor_->AddRef();
  MFCreateEventQueue(&events_);
}

WindowsSampleStream::~WindowsSampleStream() {
  Shutdown();
  if (events_ != nullptr) {
    events_.Reset();
  }
  if (reader_ != nullptr) reader_->Release();
  if (descriptor_ != nullptr) descriptor_->Release();
}

HRESULT WindowsSampleStream::GetMediaSource(IMFMediaSource** source) {
  if (source == nullptr) return E_POINTER;
  if (source_ == nullptr) return MF_E_SHUTDOWN;
  return source_.CopyTo(source);
}

HRESULT WindowsSampleStream::GetStreamDescriptor(IMFStreamDescriptor** descriptor) {
  if (descriptor == nullptr || descriptor_ == nullptr) return E_POINTER;
  return descriptor_->QueryInterface(IID_PPV_ARGS(descriptor));
}

HRESULT WindowsSampleStream::RequestSample(IUnknown* token) {
  if (reader_ == nullptr || events_ == nullptr || shutdown_.load()) return MF_E_SHUTDOWN;
  ComPtr<IUnknown> requestToken(token);
  AddRef();
  std::thread([this, requestToken] {
    ReadOneSample(requestToken.Get());
    Release();
  }).detach();
  return S_OK;
}

void WindowsSampleStream::ReadOneSample(IUnknown* token) {
  DWORD actualStream = 0;
  DWORD flags = 0;
  LONGLONG timestamp = 0;
  ComPtr<IMFSample> sample;
  HRESULT hr = S_OK;
  {
    std::lock_guard<std::mutex> lock(g_readMutex);
    if (shutdown_.load()) return;
    hr = reader_->ReadSample(sourceStreamIndex_, 0, &actualStream, &flags, &timestamp, &sample);
  }
  if (FAILED(hr) || shutdown_.load()) return;
  if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0) {
    ended_.store(true);
    events_->QueueEventParamVar(MEEndOfStream, GUID_NULL, S_OK, nullptr);
    return;
  }
  if (sample == nullptr) return;
  sample->SetSampleTime(timestamp);
  LONGLONG duration = 0;
  if (FAILED(sample->GetSampleDuration(&duration)) || duration <= 0) {
    sample->SetSampleDuration(1);
  }
  if (token != nullptr) {
    sample->SetUnknown(MFSampleExtension_Token, token);
  }
  events_->QueueEventParamUnk(MEMediaSample, GUID_NULL, S_OK, sample.Get());
}

HRESULT WindowsSampleStream::QueueStartedEvent() {
  return events_ != nullptr
      ? events_->QueueEventParamVar(MEStreamStarted, GUID_NULL, S_OK, nullptr)
      : MF_E_SHUTDOWN;
}

HRESULT WindowsSampleStream::QueueSeekedEvent() {
  return events_ != nullptr
      ? events_->QueueEventParamVar(MEStreamSeeked, GUID_NULL, S_OK, nullptr)
      : MF_E_SHUTDOWN;
}

HRESULT WindowsSampleStream::QueuePausedEvent() {
  return events_ != nullptr
      ? events_->QueueEventParamVar(MEStreamPaused, GUID_NULL, S_OK, nullptr)
      : MF_E_SHUTDOWN;
}

HRESULT WindowsSampleStream::QueueStoppedEvent() {
  return events_ != nullptr
      ? events_->QueueEventParamVar(MEStreamStopped, GUID_NULL, S_OK, nullptr)
      : MF_E_SHUTDOWN;
}

void WindowsSampleStream::Shutdown() {
  shutdown_.store(true);
  if (events_ != nullptr) {
    events_->Shutdown();
  }
  source_.Reset();
}

HRESULT WindowsSampleStream::GetEvent(DWORD flags, IMFMediaEvent** event) {
  return events_ != nullptr ? events_->GetEvent(flags, event) : MF_E_SHUTDOWN;
}
HRESULT WindowsSampleStream::BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) {
  return events_ != nullptr ? events_->BeginGetEvent(callback, state) : MF_E_SHUTDOWN;
}
HRESULT WindowsSampleStream::EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) {
  return events_ != nullptr ? events_->EndGetEvent(result, event) : MF_E_SHUTDOWN;
}
HRESULT WindowsSampleStream::QueueEvent(MediaEventType type, REFGUID extendedType,
    HRESULT status, const PROPVARIANT* value) {
  return events_ != nullptr ? events_->QueueEventParamVar(type, extendedType, status, value)
                            : MF_E_SHUTDOWN;
}

} // namespace coral
