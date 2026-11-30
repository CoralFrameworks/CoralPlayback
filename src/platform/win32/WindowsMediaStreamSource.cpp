#include "WindowsMediaStreamSource.h"

#include <mfapi.h>
#include <mferror.h>

using Microsoft::WRL::ComPtr;

namespace coral {

HRESULT WindowsMediaStreamSource::RuntimeClassInitialize(const std::string& path) {
  if (path.empty()) return E_INVALIDARG;
  const int size = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
  std::wstring url(static_cast<size_t>(size), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, url.data(), size);
  url.pop_back();
  ComPtr<IMFSourceResolver> resolver;
  HRESULT hr = MFCreateSourceResolver(&resolver);
  if (FAILED(hr)) return hr;
  MF_OBJECT_TYPE objectType = MF_OBJECT_INVALID;
  ComPtr<IUnknown> unknown;
  hr = resolver->CreateObjectFromURL(url.c_str(), MF_RESOLUTION_MEDIASOURCE, nullptr,
      &objectType, &unknown);
  if (FAILED(hr)) return hr;
  ComPtr<IMFMediaSource> source;
  hr = unknown.As(&source);
  if (FAILED(hr)) return hr;
  hr = source->CreatePresentationDescriptor(&descriptor_);
  if (FAILED(hr)) return hr;
  hr = MFCreateSourceReaderFromMediaSource(source.Get(), nullptr, &reader_);
  if (FAILED(hr)) return hr;
  return MFCreateEventQueue(&events_);
}

HRESULT WindowsMediaStreamSource::GetCharacteristics(DWORD* characteristics) {
  if (characteristics == nullptr) return E_POINTER;
  *characteristics = MFMEDIASOURCE_CAN_SEEK;
  return S_OK;
}

HRESULT WindowsMediaStreamSource::CreatePresentationDescriptor(
    IMFPresentationDescriptor** presentationDescriptor) {
  if (presentationDescriptor == nullptr || descriptor_ == nullptr) return E_POINTER;
  return descriptor_.CopyTo(presentationDescriptor);
}

HRESULT WindowsMediaStreamSource::Start(IMFPresentationDescriptor*, const GUID*,
    const PROPVARIANT*) {
  if (events_ == nullptr) return MF_E_SHUTDOWN;
  return events_->QueueEventParamVar(MESourceStarted, GUID_NULL, S_OK, nullptr);
}

HRESULT WindowsMediaStreamSource::Stop() {
  if (events_ == nullptr) return MF_E_SHUTDOWN;
  return events_->QueueEventParamVar(MESourceStopped, GUID_NULL, S_OK, nullptr);
}

HRESULT WindowsMediaStreamSource::Pause() {
  if (events_ == nullptr) return MF_E_SHUTDOWN;
  return events_->QueueEventParamVar(MESourcePaused, GUID_NULL, S_OK, nullptr);
}

HRESULT WindowsMediaStreamSource::Shutdown() {
  reader_.Reset();
  descriptor_.Reset();
  if (events_ != nullptr) {
    events_->Shutdown();
    events_.Reset();
  }
  return S_OK;
}

HRESULT WindowsMediaStreamSource::GetEvent(DWORD flags, IMFMediaEvent** event) {
  return events_ != nullptr ? events_->GetEvent(flags, event) : MF_E_SHUTDOWN;
}

HRESULT WindowsMediaStreamSource::BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) {
  return events_ != nullptr ? events_->BeginGetEvent(callback, state) : MF_E_SHUTDOWN;
}

HRESULT WindowsMediaStreamSource::EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) {
  return events_ != nullptr ? events_->EndGetEvent(result, event) : MF_E_SHUTDOWN;
}

HRESULT WindowsMediaStreamSource::QueueEvent(MediaEventType type, REFGUID extendedType,
    HRESULT status, const PROPVARIANT* value) {
  return events_ != nullptr ? events_->QueueEventParamVar(type, extendedType, status, value)
                            : MF_E_SHUTDOWN;
}

HRESULT WindowsMediaStreamSource::GetInputTrustAuthority(DWORD, REFIID, IUnknown**) {
  return E_NOINTERFACE;
}

HRESULT WindowsMediaStreamSource::GetService(REFGUID, REFIID, LPVOID*) {
  return E_NOINTERFACE;
}

} // namespace coral