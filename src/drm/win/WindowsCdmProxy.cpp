#include <coral/drm/win/WindowsCdmProxy.h>

#include <mfcontentdecryptionmodule.h>
#include <mferror.h>
#include <wrl/client.h>

#include <utility>

using Microsoft::WRL::ComPtr;

namespace coral {

WindowsCdmProxy::WindowsCdmProxy(IMFContentDecryptionModule* module,
    IMFTrustedInput* trustedInput)
    : module_(module), trustedInput_(trustedInput) {
  if (module_ != nullptr) {
    module_->AddRef();
  }
  if (trustedInput_ != nullptr) {
    trustedInput_->AddRef();
  }
}

WindowsCdmProxy::~WindowsCdmProxy() {
  Reset();
  if (trustedInput_ != nullptr) {
    trustedInput_->Release();
    trustedInput_ = nullptr;
  }
  if (module_ != nullptr) {
    module_->Release();
    module_ = nullptr;
  }
}

HRESULT WindowsCdmProxy::GetPMPServer(REFIID riid, void** result) {
  if (result == nullptr) {
    return E_POINTER;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  if (module_ == nullptr) {
    return MF_E_SHUTDOWN;
  }
  ComPtr<IMFGetService> services;
  HRESULT hr = module_->QueryInterface(IID_PPV_ARGS(&services));
  if (FAILED(hr)) {
    return hr;
  }
  return services->GetService(MF_CONTENTDECRYPTIONMODULE_SERVICE, riid, result);
}

HRESULT WindowsCdmProxy::GetInputTrustAuthority(const uint32_t streamId,
    const uint32_t streamCount, const uint8_t* contentInitData,
    const uint32_t contentInitDataSize, REFIID riid, IUnknown** result) {
  static_cast<void>(streamCount);
  if (result == nullptr) {
    return E_POINTER;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  const auto existing = authorities_.find(streamId);
  if (existing != authorities_.end()) {
    return existing->second->QueryInterface(riid, reinterpret_cast<void**>(result));
  }
  if (module_ == nullptr) {
    return MF_E_SHUTDOWN;
  }
  if (trustedInput_ == nullptr) {
    HRESULT hr = module_->CreateTrustedInput(contentInitData, contentInitDataSize,
        &trustedInput_);
    if (FAILED(hr)) {
      return hr;
    }
  }
  // GetInputTrustAuthority writes an IUnknown*; narrowing the output to another
  // interface pointer can produce a vtable mismatch.
  ComPtr<IUnknown> unknown;
  HRESULT hr = trustedInput_->GetInputTrustAuthority(streamId, riid, &unknown);
  if (FAILED(hr)) {
    return hr;
  }
  ComPtr<IMFInputTrustAuthority> authority;
  hr = unknown.As(&authority);
  if (FAILED(hr)) {
    return hr;
  }
  authority->AddRef();
  authorities_[streamId] = authority.Get();
  *result = unknown.Detach();
  return S_OK;
}

HRESULT WindowsCdmProxy::SetLastKeyId(const uint32_t streamId, REFGUID keyId) {
  std::lock_guard<std::mutex> lock(mutex_);
  lastKeyIds_[streamId] = keyId;
  return S_OK;
}

HRESULT WindowsCdmProxy::RefreshTrustedInput() {
  std::lock_guard<std::mutex> lock(mutex_);
  // A resumed source creates new ITAs from the same trusted input. Keeping the
  // trusted input alive is what lets the CDM retain its licenses across a
  // suspend/resume cycle.
  authorities_.clear();
  lastKeyIds_.clear();
  return S_OK;
}

HRESULT WindowsCdmProxy::ProcessContentEnabler(IUnknown* request,
    IMFAsyncResult* result) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (module_ == nullptr || request == nullptr || result == nullptr) {
    return E_INVALIDARG;
  }
  ComPtr<IMFContentEnabler> enabler;
  HRESULT hr = request->QueryInterface(IID_PPV_ARGS(&enabler));
  if (FAILED(hr)) {
    return hr;
  }
  return module_->SetContentEnabler(enabler.Get(), result);
}

void WindowsCdmProxy::OnHardwareContextReset() {
  Reset();
}

void WindowsCdmProxy::Reset() {
  std::lock_guard<std::mutex> lock(mutex_);
  for (auto& entry : authorities_) {
    if (entry.second != nullptr) {
      entry.second->Release();
    }
  }
  authorities_.clear();
  lastKeyIds_.clear();
  if (trustedInput_ != nullptr) {
    trustedInput_->Release();
    trustedInput_ = nullptr;
  }
}

} // namespace coral
