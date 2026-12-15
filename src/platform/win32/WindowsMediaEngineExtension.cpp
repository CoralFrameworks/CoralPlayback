#include "WindowsMediaEngineExtension.h"

#include <mfapi.h>
#include <mferror.h>

using Microsoft::WRL::ComPtr;

namespace coral {

HRESULT WindowsMediaEngineExtension::SetMediaSource(IUnknown* source) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (shutdown_) {
    return MF_E_SHUTDOWN;
  }
  source_ = source;
  return S_OK;
}

void WindowsMediaEngineExtension::Shutdown() {
  std::lock_guard<std::mutex> lock(mutex_);
  if (!shutdown_) {
    shutdown_ = true;
    source_.Reset();
  }
}

HRESULT WindowsMediaEngineExtension::CanPlayType(BOOL, BSTR,
    MF_MEDIA_ENGINE_CANPLAY* answer) {
  if (answer == nullptr) {
    return E_POINTER;
  }
  *answer = MF_MEDIA_ENGINE_CANPLAY_MAYBE;
  return S_OK;
}

HRESULT WindowsMediaEngineExtension::BeginCreateObject(BSTR, IMFByteStream*,
    MF_OBJECT_TYPE type, IUnknown** cancelCookie, IMFAsyncCallback* callback,
    IUnknown* state) {
  if (cancelCookie != nullptr) {
    *cancelCookie = nullptr;
  }
  if (type != MF_OBJECT_MEDIASOURCE || callback == nullptr) {
    return MF_E_UNEXPECTED;
  }
  ComPtr<IUnknown> source;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (shutdown_) {
      return MF_E_SHUTDOWN;
    }
    source = source_;
  }
  if (source == nullptr) {
    return MF_E_UNEXPECTED;
  }
  ComPtr<IMFAsyncResult> asyncResult;
  HRESULT hr = MFCreateAsyncResult(source.Get(), callback, state, &asyncResult);
  if (FAILED(hr)) {
    return hr;
  }
  asyncResult->SetStatus(S_OK);
  pendingCreate_ = true;
  return callback->Invoke(asyncResult.Get());
}

HRESULT WindowsMediaEngineExtension::CancelObjectCreation(IUnknown*) {
  return MF_E_UNEXPECTED;
}

HRESULT WindowsMediaEngineExtension::EndCreateObject(IMFAsyncResult* result,
    IUnknown** object) {
  if (object == nullptr) {
    return E_POINTER;
  }
  *object = nullptr;
  if (!pendingCreate_) {
    return MF_E_UNEXPECTED;
  }
  HRESULT hr = result != nullptr ? result->GetStatus() : E_FAIL;
  if (FAILED(hr)) {
    return hr;
  }
  hr = result->GetObject(object);
  if (SUCCEEDED(hr)) {
    pendingCreate_ = false;
  }
  return hr;
}

} // namespace coral