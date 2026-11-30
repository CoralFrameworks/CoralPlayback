#include "WindowsMediaStream.h"

#include <mferror.h>
#include <mfreadwrite.h>

using Microsoft::WRL::ComPtr;

namespace coral {

WindowsMediaStream::WindowsMediaStream(DWORD streamId, IMFSourceReader* reader,
    IMFMediaEventQueue* events) : streamId_(streamId), sourceReader_(reader), events_(events) {
  if (sourceReader_ != nullptr) sourceReader_->AddRef();
}
WindowsMediaStream::~WindowsMediaStream() {
  if (sourceReader_ != nullptr) sourceReader_->Release();
}

HRESULT WindowsMediaStream::GetMediaSource(IMFMediaSource**) { return E_NOTIMPL; }
HRESULT WindowsMediaStream::GetStreamDescriptor(IMFStreamDescriptor**) { return E_NOTIMPL; }
HRESULT WindowsMediaStream::RequestSample(IUnknown*) {
  if (sourceReader_ == nullptr || events_ == nullptr) return MF_E_SHUTDOWN;
  DWORD stream = 0; DWORD flags = 0; LONGLONG ts = 0;
  Microsoft::WRL::ComPtr<IMFSample> sample;
  HRESULT hr = sourceReader_->ReadSample(streamId_, 0, &stream, &flags, &ts, &sample);
  if (FAILED(hr)) return hr;
  if ((flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0) {
    return events_->QueueEventParamVar(MEEndOfStream, GUID_NULL, S_OK, nullptr);
  }
  if (sample != nullptr) {
    return events_->QueueEventParamUnk(MEMediaSample, GUID_NULL, S_OK, sample.Get());
  }
  return S_OK;
}
HRESULT WindowsMediaStream::GetEvent(DWORD flags, IMFMediaEvent** event) {
  return events_ != nullptr ? events_->GetEvent(flags, event) : MF_E_SHUTDOWN;
}
HRESULT WindowsMediaStream::BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) {
  return events_ != nullptr ? events_->BeginGetEvent(callback, state) : MF_E_SHUTDOWN;
}
HRESULT WindowsMediaStream::EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) {
  return events_ != nullptr ? events_->EndGetEvent(result, event) : MF_E_SHUTDOWN;
}
HRESULT WindowsMediaStream::QueueEvent(MediaEventType type, REFGUID extendedType,
    HRESULT status, const PROPVARIANT* value) {
  return events_ != nullptr ? events_->QueueEventParamVar(type, extendedType, status, value)
                            : MF_E_SHUTDOWN;
}

} // namespace coral