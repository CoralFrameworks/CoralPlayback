#include "WindowsTrustedMediaSource.h"

#include <mferror.h>

#include <utility>

using Microsoft::WRL::ComPtr;

namespace coral {

WindowsTrustedMediaSource::WindowsTrustedMediaSource(IMFMediaSource* source,
    WindowsCdmProxy* proxy, std::vector<uint8_t> contentInitData)
    : source_(source), proxy_(proxy), contentInitData_(std::move(contentInitData)) {
  if (proxy_ != nullptr) {
    // A resumed source starts with an empty ITA cache; this also clears the
    // last-key-ID hints that belonged to a previous playback instance.
    proxy_->RefreshTrustedInput();
  }
}

WindowsTrustedMediaSource::~WindowsTrustedMediaSource() = default;

HRESULT STDMETHODCALLTYPE WindowsTrustedMediaSource::QueryInterface(REFIID riid, void** object) {
  if (object == nullptr) {
    return E_POINTER;
  }
  *object = nullptr;
  if (riid == IID_IUnknown || riid == __uuidof(IMFMediaSource)) {
    *object = static_cast<IMFMediaSource*>(this);
    AddRef();
    return S_OK;
  }
  if (riid == __uuidof(IMFTrustedInput) && proxy_ != nullptr) {
    *object = static_cast<IMFTrustedInput*>(this);
    AddRef();
    return S_OK;
  }
  if (riid == __uuidof(IMFGetService)) {
    *object = static_cast<IMFGetService*>(this);
    AddRef();
    return S_OK;
  }

  if (source_ != nullptr) {
    return source_->QueryInterface(riid, object);
  }
  return E_NOINTERFACE;
}

HRESULT WindowsTrustedMediaSource::GetCharacteristics(DWORD* characteristics) {
  return source_ != nullptr ? source_->GetCharacteristics(characteristics) : MF_E_SHUTDOWN;
}

HRESULT WindowsTrustedMediaSource::CreatePresentationDescriptor(
    IMFPresentationDescriptor** presentationDescriptor) {
  if (source_ == nullptr) {
    return MF_E_SHUTDOWN;
  }
  HRESULT hr = source_->CreatePresentationDescriptor(presentationDescriptor);
  if (SUCCEEDED(hr) && presentationDescriptor != nullptr) {
    updateProtectionInfo(*presentationDescriptor);
  }
  return hr;
}

HRESULT WindowsTrustedMediaSource::Start(IMFPresentationDescriptor* presentationDescriptor,
    const GUID* timeFormat, const PROPVARIANT* startPosition) {
  if (source_ == nullptr) {
    return MF_E_SHUTDOWN;
  }
  if (presentationDescriptor != nullptr) {
    updateProtectionInfo(presentationDescriptor);
  }
  return source_->Start(presentationDescriptor, timeFormat, startPosition);
}

HRESULT WindowsTrustedMediaSource::Stop() {
  return source_ != nullptr ? source_->Stop() : MF_E_SHUTDOWN;
}

HRESULT WindowsTrustedMediaSource::Pause() {
  return source_ != nullptr ? source_->Pause() : MF_E_SHUTDOWN;
}

HRESULT WindowsTrustedMediaSource::Shutdown() {
  ShutdownProxy();
  return source_ != nullptr ? source_->Shutdown() : S_OK;
}

HRESULT WindowsTrustedMediaSource::GetEvent(DWORD flags, IMFMediaEvent** event) {
  return source_ != nullptr ? source_->GetEvent(flags, event) : MF_E_SHUTDOWN;
}

HRESULT WindowsTrustedMediaSource::BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) {
  return source_ != nullptr ? source_->BeginGetEvent(callback, state) : MF_E_SHUTDOWN;
}

HRESULT WindowsTrustedMediaSource::EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) {
  return source_ != nullptr ? source_->EndGetEvent(result, event) : MF_E_SHUTDOWN;
}

HRESULT WindowsTrustedMediaSource::QueueEvent(MediaEventType type, REFGUID extendedType,
    HRESULT status, const PROPVARIANT* value) {
  return source_ != nullptr ? source_->QueueEvent(type, extendedType, status, value)
                            : MF_E_SHUTDOWN;
}

HRESULT WindowsTrustedMediaSource::GetInputTrustAuthority(DWORD streamId, REFIID riid,
    IUnknown** object) {
  if (proxy_ == nullptr) {
    return MF_E_NOT_PROTECTED;
  }
  if (hasProtectionInfo_ && protectedStreams_.count(streamId) == 0) {
    return MF_E_NOT_PROTECTED;
  }
  return proxy_->GetInputTrustAuthority(streamId, streamCount_,
      contentInitData_.data(), static_cast<uint32_t>(contentInitData_.size()), riid, object);
}

HRESULT WindowsTrustedMediaSource::GetService(REFGUID service, REFIID riid, LPVOID* result) {
  if (proxy_ != nullptr && service == MF_CONTENTDECRYPTIONMODULE_SERVICE) {
    return proxy_->GetPMPServer(riid, result);
  }
  if (source_ == nullptr) {
    return MF_E_SHUTDOWN;
  }
  ComPtr<IMFGetService> services;
  HRESULT hr = source_.As(&services);
  if (FAILED(hr)) {
    return hr;
  }
  return services->GetService(service, riid, result);
}

void WindowsTrustedMediaSource::updateProtectionInfo(
    IMFPresentationDescriptor* presentationDescriptor) {
  protectedStreams_.clear();
  hasProtectionInfo_ = false;
  streamCount_ = 0;
  if (presentationDescriptor == nullptr ||
      FAILED(presentationDescriptor->GetStreamDescriptorCount(&streamCount_))) {
    return;
  }
  for (DWORD index = 0; index < streamCount_; ++index) {
    BOOL selected = FALSE;
    ComPtr<IMFStreamDescriptor> streamDescriptor;
    if (FAILED(presentationDescriptor->GetStreamDescriptorByIndex(index, &selected,
            &streamDescriptor))) {
      continue;
    }
    static_cast<void>(selected);
    DWORD streamId = 0;
    if (FAILED(streamDescriptor->GetStreamIdentifier(&streamId))) {
      continue;
    }
    UINT32 protectedStream = 0;
    if (SUCCEEDED(streamDescriptor->GetUINT32(MF_SD_PROTECTED, &protectedStream))) {
      hasProtectionInfo_ = true;
      if (protectedStream != 0) {
        protectedStreams_.insert(streamId);
      }
    }
  }
}

void WindowsTrustedMediaSource::ShutdownProxy() {
  if (proxy_ != nullptr) {
    proxy_->Reset();
    proxy_ = nullptr;
  }
}

} // namespace coral