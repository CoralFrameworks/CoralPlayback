#include "WindowsContentProtectionManager.h"

#include <mfapi.h>
#include <mferror.h>
#include <windows.foundation.collections.h>
#include <wrl/wrappers/corewrappers.h>

using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Wrappers::HString;

namespace coral {

HRESULT WindowsContentProtectionManager::RuntimeClassInitialize() {
  return RoActivateInstance(
      HString::MakeReference(RuntimeClass_Windows_Foundation_Collections_PropertySet).Get(),
      &properties_);
}

HRESULT WindowsContentProtectionManager::SetCdmProxy(WindowsCdmProxy* proxy) {
  if (proxy == nullptr) {
    return E_INVALIDARG;
  }
  proxy_ = proxy;
  ComPtr<ABI::Windows::Media::Protection::IMediaProtectionPMPServer> server;
  HRESULT hr = proxy->GetPMPServer(IID_PPV_ARGS(&server));
  if (FAILED(hr)) {
    return hr;
  }
  ComPtr<ABI::Windows::Foundation::Collections::IMap<HSTRING, IInspectable*>> map;
  hr = properties_.As(&map);
  if (FAILED(hr)) {
    return hr;
  }
  ComPtr<IInspectable> inspectable;
  hr = server.As(&inspectable);
  if (FAILED(hr)) {
    return hr;
  }
  HString key;
  hr = key.Set(L"Windows.Media.Protection.MediaProtectionPMPServer");
  if (FAILED(hr)) {
    return hr;
  }
  boolean replaced = FALSE;
  return map->Insert(key.Get(), inspectable.Get(), &replaced);
}

void WindowsContentProtectionManager::Shutdown() {
  proxy_ = nullptr;
}

HRESULT WindowsContentProtectionManager::BeginEnableContent(IMFActivate* enablerActivate,
    IMFTopology* topology, IMFAsyncCallback* callback, IUnknown* state) {
  static_cast<void>(topology);
  if (enablerActivate == nullptr || callback == nullptr) {
    return E_INVALIDARG;
  }
  if (proxy_ == nullptr) {
    return MF_E_SHUTDOWN;
  }
  ComPtr<IUnknown> unknown;
  HRESULT hr = enablerActivate->ActivateObject(IID_PPV_ARGS(&unknown));
  if (FAILED(hr)) {
    return hr;
  }
  GUID enablerType = GUID_NULL;
  ComPtr<IMFContentEnabler> contentEnabler;
  if (SUCCEEDED(unknown.As(&contentEnabler))) {
    contentEnabler->GetEnableType(&enablerType);
  } else {
    ComPtr<ABI::Windows::Media::Protection::IMediaProtectionServiceRequest> request;
    if (SUCCEEDED(unknown.As(&request))) {
      request->get_Type(&enablerType);
    }
  }
  if (enablerType == MFENABLETYPE_MF_RebootRequired) {
    return MF_E_REBOOT_REQUIRED;
  }
  if (enablerType == MFENABLETYPE_MF_UpdateRevocationInformation) {
    return MF_E_GRL_VERSION_TOO_LOW;
  }
  if (enablerType == MFENABLETYPE_MF_UpdateUntrustedComponent) {
    return HRESULT_FROM_WIN32(ERROR_INVALID_IMAGE_HASH);
  }

  ComPtr<IMFAsyncResult> result;
  hr = MFCreateAsyncResult(nullptr, callback, state, &result);
  if (FAILED(hr)) {
    return hr;
  }
  // The CDM completes the async result once it has processed the enabler.
  hr = proxy_->ProcessContentEnabler(unknown.Get(), result.Get());
  if (FAILED(hr)) {
    // Complete the request so the Media Engine does not wait forever for a CDM
    // that rejected the enabler.
    result->SetStatus(hr);
    MFInvokeCallback(result.Get());
  }
  return hr;
}

HRESULT WindowsContentProtectionManager::EndEnableContent(IMFAsyncResult* result) {
  // The CDM owns the result status. Returning the status here would make the
  // Media Engine abort on a recoverable enabler; Chromium reports success and
  // lets the CDM's status decide the session state.
  static_cast<void>(result);
  return S_OK;
}

HRESULT WindowsContentProtectionManager::add_ServiceRequested(
    ABI::Windows::Media::Protection::IServiceRequestedEventHandler*, EventRegistrationToken*) {
  return E_NOTIMPL;
}

HRESULT WindowsContentProtectionManager::remove_ServiceRequested(EventRegistrationToken) {
  return E_NOTIMPL;
}

HRESULT WindowsContentProtectionManager::add_RebootNeeded(
    ABI::Windows::Media::Protection::IRebootNeededEventHandler*, EventRegistrationToken*) {
  return E_NOTIMPL;
}

HRESULT WindowsContentProtectionManager::remove_RebootNeeded(EventRegistrationToken) {
  return E_NOTIMPL;
}

HRESULT WindowsContentProtectionManager::add_ComponentLoadFailed(
    ABI::Windows::Media::Protection::IComponentLoadFailedEventHandler*,
    EventRegistrationToken*) {
  return E_NOTIMPL;
}

HRESULT WindowsContentProtectionManager::remove_ComponentLoadFailed(EventRegistrationToken) {
  return E_NOTIMPL;
}

HRESULT WindowsContentProtectionManager::get_Properties(
    ABI::Windows::Foundation::Collections::IPropertySet** properties) {
  if (properties == nullptr || properties_ == nullptr) {
    return E_POINTER;
  }
  return properties_.CopyTo(properties);
}

} // namespace coral
