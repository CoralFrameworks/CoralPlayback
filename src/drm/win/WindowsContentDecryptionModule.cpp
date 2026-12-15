#include <coral/drm/win/WindowsContentDecryptionModule.h>

#include <coral/drm/DrmKeySystem.h>

#include <mfmediaengine.h>
#include <propvarutil.h>
#include <propsys.h>
#include <propkey.h>
#include <mfapi.h>
#include <mfobjects.h>
#include <shlwapi.h>

#include <wrl/client.h>
#include <wrl/implements.h>

#include <exception>
#include <mutex>
#include <utility>
#include <vector>

namespace coral {
namespace {

using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Make;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;
using Microsoft::WRL::ClassicCom;

std::wstring toWide(const std::string& text) {
  if (text.empty()) {
    return {};
  }
  const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
      nullptr, 0);
  std::wstring wide(static_cast<size_t>(length), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), length);
  return wide;
}

class SessionCallbacks final
    : public RuntimeClass<RuntimeClassFlags<ClassicCom>,
          IMFContentDecryptionModuleSessionCallbacks> {
public:
  SessionCallbacks() : messageEvent(CreateEventW(nullptr, FALSE, FALSE, nullptr)),
      keyEvent(CreateEventW(nullptr, FALSE, FALSE, nullptr)) {}
  ~SessionCallbacks() {
    if (messageEvent != nullptr) {
      CloseHandle(messageEvent);
    }
    if (keyEvent != nullptr) {
      CloseHandle(keyEvent);
    }
  }

  HANDLE messageEvent = nullptr;
  HANDLE keyEvent = nullptr;
  std::vector<uint8_t> message;
  std::string destinationUrl;

  HRESULT STDMETHODCALLTYPE KeyMessage(const MF_MEDIAKEYSESSION_MESSAGETYPE messageType,
      const BYTE* value, const DWORD size, LPCWSTR destination) override {
    static_cast<void>(messageType);
    std::lock_guard<std::mutex> lock(mutex);
    message.clear();
    if (value != nullptr && size > 0) {
      message.assign(value, value + size);
    }
    if (messageEvent != nullptr) {
      SetEvent(messageEvent);
    }
    destinationUrl.clear();
    if (destination != nullptr) {
      const int length = WideCharToMultiByte(CP_UTF8, 0, destination, -1, nullptr, 0, nullptr, nullptr);
      if (length > 1) {
        std::string url(static_cast<size_t>(length - 1), '\0');
        WideCharToMultiByte(CP_UTF8, 0, destination, -1, url.data(), length - 1, nullptr, nullptr);
        destinationUrl = std::move(url);
      }
    }
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE KeyStatusChanged() override {
    if (keyEvent != nullptr) {
      SetEvent(keyEvent);
    }
    return S_OK;
  }

  std::mutex mutex;
};

} // namespace

namespace {

const GUID kGuidObjectStream = {0x3e73735c, 0xe6c0, 0x481d,
    {0x82, 0x60, 0xee, 0x5d, 0xb1, 0x34, 0x3b, 0x5f}};
const GUID kGuidClassName = {0x77631a31, 0xe5e7, 0x4785,
    {0xbf, 0x17, 0x20, 0xf5, 0x7b, 0x22, 0x48, 0x02}};
const CLSID kClsidEmeStoreActivate = {0x2df7b51e, 0x797b, 0x4d06,
    {0xbe, 0x71, 0xd1, 0x4a, 0x52, 0xcf, 0x84, 0x21}};

class PmpHostApp final
    : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IMFPMPHostApp> {
public:
  HRESULT RuntimeClassInitialize(ComPtr<IMFPMPHost> host) {
    host_ = std::move(host);
    return host_ != nullptr ? S_OK : E_POINTER;
  }

  HRESULT STDMETHODCALLTYPE LockProcess() override {
    return host_ != nullptr ? host_->LockProcess() : E_UNEXPECTED;
  }

  HRESULT STDMETHODCALLTYPE UnlockProcess() override {
    return host_ != nullptr ? host_->UnlockProcess() : E_UNEXPECTED;
  }

  HRESULT STDMETHODCALLTYPE ActivateClassById(
      LPCWSTR id, IStream* stream, REFIID iid, void** activated) override {
    if (host_ == nullptr || id == nullptr || activated == nullptr) {
      return E_POINTER;
    }
    ComPtr<IMFAttributes> attributes;
    HRESULT result = MFCreateAttributes(&attributes, 2);
    if (FAILED(result)) {
      return result;
    }
    result = attributes->SetString(kGuidClassName, id);
    if (FAILED(result)) {
      return result;
    }
    if (stream != nullptr) {
      STATSTG stat{};
      result = stream->Stat(&stat, STATFLAG_NONAME);
      if (FAILED(result)) {
        return result;
      }
      std::vector<uint8_t> blob(static_cast<size_t>(stat.cbSize.LowPart));
      ULONG read = 0;
      result = stream->Read(blob.data(), static_cast<ULONG>(blob.size()), &read);
      if (FAILED(result)) {
        return result;
      }
      result = attributes->SetBlob(kGuidObjectStream, blob.data(), read);
      if (FAILED(result)) {
        return result;
      }
    }
    ComPtr<IStream> serialized;
    result = CreateStreamOnHGlobal(nullptr, TRUE, &serialized);
    if (FAILED(result)) {
      return result;
    }
    result = MFSerializeAttributesToStream(attributes.Get(), 0, serialized.Get());
    if (FAILED(result)) {
      return result;
    }
    LARGE_INTEGER zero{};
    serialized->Seek(zero, STREAM_SEEK_SET, nullptr);
    ComPtr<IMFActivate> activator;
    result = host_->CreateObjectByCLSID(kClsidEmeStoreActivate, serialized.Get(),
        IID_PPV_ARGS(&activator));
    if (FAILED(result)) {
      return result;
    }
    return activator->ActivateObject(iid, activated);
  }

private:
  ComPtr<IMFPMPHost> host_;
};

} // namespace
struct WindowsDrmSession::Impl {
  ComPtr<IMFContentDecryptionModuleFactory> factory;
  ComPtr<IMFContentDecryptionModuleAccess> access;
  ComPtr<IMFContentDecryptionModule> module;
  ComPtr<IMFContentDecryptionModuleSession> session;
  ComPtr<IMFTrustedInput> trustedInput;
  ComPtr<SessionCallbacks> callbacks;
  bool comInitialized = false;
};

WindowsDrmSession::WindowsDrmSession(IMFContentDecryptionModuleFactory* factory,
    std::string keySystem, std::shared_ptr<DrmLicenseCallback> callback,
    const DrmInitData& initData)
    : keySystem_(std::move(keySystem)),
      callback_(std::move(callback)),
      initData_(initData),
      impl_(std::make_unique<Impl>()) {
  const HRESULT comResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  impl_->comInitialized = SUCCEEDED(comResult);
  impl_->factory = factory;
  try {
    state_ = open() ? State::kLoaded : State::kError;
  } catch (const std::exception& error) {
    error_ = std::string("Windows CDM: ") + error.what();
    state_ = State::kError;
  } catch (...) {
    error_ = "Windows CDM: unknown exception";
    state_ = State::kError;
  }
}

WindowsDrmSession::~WindowsDrmSession() {
  if (impl_ != nullptr && impl_->session != nullptr) {
    impl_->session->Close();
  }
  if (impl_ != nullptr && impl_->comInitialized) {
    CoUninitialize();
  }
}

bool WindowsDrmSession::open() {
  if (impl_->factory == nullptr) {
    error_ = "Windows CDM: no factory";
    return false;
  }
  const std::wstring keySystem = toWide(keySystem_);
  ComPtr<IPropertyStore> accessConfig;
  HRESULT result = PSCreateMemoryPropertyStore(IID_PPV_ARGS(&accessConfig));
  if (FAILED(result) || accessConfig == nullptr) {
    error_ = "Windows CDM: no access configuration";
    return false;
  }
  BSTR* initTypes = static_cast<BSTR*>(CoTaskMemAlloc(sizeof(BSTR)));
  initTypes[0] = SysAllocString(L"cenc");
  PROPVARIANT initDataTypes;
  PropVariantInit(&initDataTypes);
  initDataTypes.vt = VT_VECTOR | VT_BSTR;
  initDataTypes.cabstr.cElems = 1;
  initDataTypes.cabstr.pElems = initTypes;
  result = accessConfig->SetValue(MF_EME_INITDATATYPES, initDataTypes);
  PropVariantClear(&initDataTypes);
  if (FAILED(result)) {
    error_ = "Windows CDM: no init data types";
    return false;
  }
  PROPVARIANT capabilities;
  PropVariantInit(&capabilities);
  capabilities.vt = VT_VARIANT | VT_VECTOR;
  capabilities.capropvar.cElems = 0;
  capabilities.capropvar.pElems = nullptr;
  accessConfig->SetValue(MF_EME_AUDIOCAPABILITIES, capabilities);
  accessConfig->SetValue(MF_EME_VIDEOCAPABILITIES, capabilities);
  PropVariantClear(&capabilities);
  PROPVARIANT requirement;
  PropVariantInit(&requirement);
  requirement.vt = VT_UI4;
  requirement.ulVal = MF_MEDIAKEYS_REQUIREMENT_OPTIONAL;
  accessConfig->SetValue(MF_EME_PERSISTEDSTATE, requirement);
  accessConfig->SetValue(MF_EME_DISTINCTIVEID, requirement);
  PropVariantClear(&requirement);
  IPropertyStore* configs[] = {accessConfig.Get()};
  result = impl_->factory->CreateContentDecryptionModuleAccess(
      keySystem.c_str(), configs, 1, &impl_->access);
  if (FAILED(result) || impl_->access == nullptr) {
    error_ = "Windows CDM: no access for the key system";
    return false;
  }
  ComPtr<IPropertyStore> moduleConfig;
  if (SUCCEEDED(PSCreateMemoryPropertyStore(IID_PPV_ARGS(&moduleConfig))) &&
      moduleConfig != nullptr) {
    // The CDM requires an origin and a persistent store directory even for a temporary session.
    const PROPERTYKEY originKey = {{0x1218a3e2, 0xcfb0, 0x4c98,
        {0x90, 0xe5, 0x5f, 0x58, 0x18, 0xd4, 0xb6, 0x7e}}, PID_FIRST_USABLE};
    PROPVARIANT origin;
    PropVariantInit(&origin);
    if (SUCCEEDED(InitPropVariantFromString(L"https://coral.local", &origin))) {
      moduleConfig->SetValue(originKey, origin);
      PropVariantClear(&origin);
    }
    wchar_t tempPath[MAX_PATH] = {};
    const DWORD tempLength = GetTempPathW(MAX_PATH, tempPath);
    if (tempLength > 0 && tempLength < MAX_PATH) {
      std::wstring storePath(tempPath);
      storePath.append(L"coral-cdm");
      CreateDirectoryW(storePath.c_str(), nullptr);
      PROPVARIANT path;
      PropVariantInit(&path);
      if (SUCCEEDED(InitPropVariantFromString(storePath.c_str(), &path))) {
        moduleConfig->SetValue(MF_CONTENTDECRYPTIONMODULE_STOREPATH, path);
        PropVariantClear(&path);
      }
    }
  }
  result = impl_->access->CreateContentDecryptionModule(moduleConfig.Get(), &impl_->module);
  if (FAILED(result) || impl_->module == nullptr) {
    error_ = "Windows CDM: the module could not be created";
    return false;
  }
  if (keySystem_.find("playready") != std::string::npos) {
    // PlayReady requires a PMP host before GenerateRequest, even for a
    // temporary session. The CDM exposes the host as MF_CONTENTDECRYPTIONMODULE_SERVICE.
    ComPtr<IMFGetService> service;
    if (SUCCEEDED(impl_->module.As(&service)) && service != nullptr) {
      ComPtr<IMFPMPHost> pmpHost;
      if (SUCCEEDED(service->GetService(MF_CONTENTDECRYPTIONMODULE_SERVICE,
              IID_PPV_ARGS(&pmpHost))) &&
          pmpHost != nullptr) {
        ComPtr<PmpHostApp> pmpHostApp;
        if (SUCCEEDED(MakeAndInitialize<PmpHostApp>(&pmpHostApp, pmpHost))) {
          impl_->module->SetPMPHostApp(pmpHostApp.Get());
        }
      }
    }
  }
  impl_->callbacks = Make<SessionCallbacks>();
  result = impl_->module->CreateSession(
      MF_MEDIAKEYSESSION_TYPE_TEMPORARY, impl_->callbacks.Get(), &impl_->session);
  if (FAILED(result) || impl_->session == nullptr) {
    error_ = "Windows CDM: the session could not be created";
    return false;
  }
  cryptoConfig_ = std::make_shared<WindowsCryptoConfig>();
  cryptoConfig_->module = impl_->module.Get();
  cryptoConfig_->session = impl_->session.Get();
  const auto& schemes = initData_.getSchemeData();
  const DrmSchemeInitData* scheme =
      findDrmScheme(initData_, DrmKeySystem::kPlayReady);
  if (scheme == nullptr) {
    scheme = findDrmScheme(initData_, DrmKeySystem::kWidevine);
  }
  if (scheme == nullptr) {
    scheme = findDrmScheme(initData_, DrmKeySystem::kClearKey);
  }
  if (scheme == nullptr && !schemes.empty()) {
    scheme = &schemes.front();
  }
  if (scheme == nullptr || (scheme->data.empty() && scheme->keyId.empty())) {
    error_ = "Windows CDM: no PSSH, KID or init data";
    return false;
  }
  const DrmKeySystem contentKeySystem = drmKeySystemForType(scheme->type);
  const bool keyIdsOnly = scheme->data.empty() && !scheme->keyId.empty() &&
      (contentKeySystem == DrmKeySystem::kWidevine || contentKeySystem == DrmKeySystem::kClearKey);
  std::vector<uint8_t> pssh = scheme->data;
  bool useKeyIds = keyIdsOnly;
  if (keyIdsOnly) {
    pssh = scheme->keyId;
  }
  const bool isPsshBox = pssh.size() >= 8 && pssh[4] == 'p' && pssh[5] == 's' && pssh[6] == 's' &&
      pssh[7] == 'h';
  if (contentKeySystem == DrmKeySystem::kPlayReady && !isPsshBox &&
      !pssh.empty()) {
    // mspr:pro carries the WRM header, not a pssh box. Wrap it in a version-0 PlayReady pssh.
    static constexpr uint8_t kPlayReadyUuid[16] = {0x9a, 0x04, 0xf0, 0x79, 0x98, 0x40, 0x42, 0x86,
        0xab, 0x92, 0xe6, 0x5b, 0xe0, 0x88, 0x5f, 0x95};
    const uint32_t boxSize = 32 + static_cast<uint32_t>(pssh.size());
    std::vector<uint8_t> box;
    box.reserve(boxSize);
    box.insert(box.end(), {static_cast<uint8_t>(boxSize >> 24), static_cast<uint8_t>(boxSize >> 16),
        static_cast<uint8_t>(boxSize >> 8), static_cast<uint8_t>(boxSize)});
    box.insert(box.end(), {'p', 's', 's', 'h', 0, 0, 0, 0});
    box.insert(box.end(), std::begin(kPlayReadyUuid), std::end(kPlayReadyUuid));
    const uint32_t dataSize = static_cast<uint32_t>(pssh.size());
    box.insert(box.end(), {static_cast<uint8_t>(dataSize >> 24),
        static_cast<uint8_t>(dataSize >> 16), static_cast<uint8_t>(dataSize >> 8),
        static_cast<uint8_t>(dataSize)});
    box.insert(box.end(), pssh.begin(), pssh.end());
    pssh = std::move(box);
  }
  if (!useKeyIds && !pssh.empty() && SUCCEEDED(impl_->module->CreateTrustedInput(
          pssh.data(), static_cast<DWORD>(pssh.size()), &impl_->trustedInput))) {
    cryptoConfig_->trustedInput = impl_->trustedInput.Get();
  }
  const std::wstring initDataType =
      useKeyIds || scheme->type.find("keyids") != std::string::npos ? L"keyids" : L"cenc";
  result = impl_->session->GenerateRequest(initDataType.c_str(), pssh.data(),
      static_cast<DWORD>(pssh.size()));
  if (FAILED(result)) {
    error_ = "Windows CDM: GenerateRequest failed (" +
        std::to_string(static_cast<long>(result)) + ")";
    return false;
  }
  if (impl_->callbacks->messageEvent != nullptr) {
    WaitForSingleObject(impl_->callbacks->messageEvent, 5000);
  }
  std::vector<uint8_t> challenge;
  std::string destinationUrl;
  {
    std::lock_guard<std::mutex> lock(impl_->callbacks->mutex);
    challenge = impl_->callbacks->message;
    destinationUrl = impl_->callbacks->destinationUrl;
  }
  if (challenge.empty()) {
    error_ = "Windows CDM: the CDM produced no license challenge";
    return false;
  }
  if (callback_ == nullptr) {
    error_ = "Windows CDM: no license callback";
    return false;
  }
  const std::vector<uint8_t> license =
      callback_->requestLicense(keySystem_, challenge, destinationUrl);
  if (license.empty()) {
    error_ = "Windows CDM: the license response is empty";
    return false;
  }
  result = impl_->session->Update(license.data(), static_cast<DWORD>(license.size()));
  if (FAILED(result)) {
    error_ = "Windows CDM: Update failed";
    return false;
  }
  return updateKeyStatus();
}

bool WindowsDrmSession::updateKeyStatus() {
  for (int attempt = 0; attempt < 100; ++attempt) {
    MFMediaKeyStatus* statuses = nullptr;
    UINT count = 0;
    if (FAILED(impl_->session->GetKeyStatuses(&statuses, &count))) {
      error_ = "Windows CDM: key status is unavailable";
      return false;
    }
    bool usable = false;
    bool pending = false;
    bool restricted = false;
    for (UINT i = 0; i < count; ++i) {
      if (statuses[i].eMediaKeyStatus == MF_MEDIAKEY_STATUS_USABLE) {
        usable = true;
      } else if (statuses[i].eMediaKeyStatus == MF_MEDIAKEY_STATUS_STATUS_PENDING) {
        pending = true;
      } else if (statuses[i].eMediaKeyStatus == MF_MEDIAKEY_STATUS_OUTPUT_RESTRICTED ||
          statuses[i].eMediaKeyStatus == MF_MEDIAKEY_STATUS_OUTPUT_DOWNSCALED) {
        restricted = true;
      }
      if (statuses[i].pbKeyId != nullptr) {
        CoTaskMemFree(statuses[i].pbKeyId);
      }
    }
    CoTaskMemFree(statuses);
    if (usable) {
      return true;
    }
    if (restricted) {
      error_ = "Windows CDM: the output is restricted";
      return false;
    }
    if (!pending && count > 0) {
      break;
    }
    if (impl_->callbacks != nullptr && impl_->callbacks->keyEvent != nullptr) {
      WaitForSingleObject(impl_->callbacks->keyEvent, 100);
    } else {
      Sleep(100);
    }
  }
  error_ = "Windows CDM: the license contains no usable key";
  return false;
}

bool WindowsDrmSession::renewLicense() {
  if (impl_ == nullptr) {
    return false;
  }
  if (impl_->session != nullptr) {
    impl_->session->Close();
  }
  impl_->session.Reset();
  impl_->trustedInput.Reset();
  impl_->module.Reset();
  impl_->access.Reset();
  impl_->callbacks.Reset();
  cryptoConfig_.reset();
  error_.clear();
  state_ = State::kLoading;
  const bool opened = open();
  state_ = opened ? State::kLoaded : State::kError;
  return opened;
}

WindowsDrmSessionManager::WindowsDrmSessionManager(IMFContentDecryptionModuleFactory* factory,
    std::string keySystem, std::shared_ptr<DrmLicenseCallback> callback)
    : factory_(factory), keySystem_(std::move(keySystem)), callback_(std::move(callback)) {
  if (factory_ != nullptr) {
    factory_->AddRef();
  }
}

WindowsDrmSessionManager::~WindowsDrmSessionManager() {
  if (factory_ != nullptr) {
    factory_->Release();
  }
}

std::shared_ptr<WindowsDrmSessionManager> WindowsDrmSessionManager::create(std::string keySystem,
    std::shared_ptr<DrmLicenseCallback> callback) {
  ComPtr<IMFMediaEngineClassFactory4> classFactory;
  if (FAILED(CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_INPROC_SERVER,
          IID_PPV_ARGS(&classFactory))) ||
      classFactory == nullptr) {
    return nullptr;
  }
  ComPtr<IMFContentDecryptionModuleFactory> factory;
  const std::wstring wideKeySystem = toWide(keySystem);
  if (FAILED(classFactory->CreateContentDecryptionModuleFactory(wideKeySystem.c_str(),
          IID_PPV_ARGS(&factory))) ||
      factory == nullptr) {
    return nullptr;
  }
  return std::make_shared<WindowsDrmSessionManager>(factory.Get(), std::move(keySystem),
      std::move(callback));
}

std::shared_ptr<DrmSession> WindowsDrmSessionManager::acquireSession(
    const DrmInitData& initData) {
  if (initData.isEmpty() || factory_ == nullptr) {
    return nullptr;
  }
  return std::make_shared<WindowsDrmSession>(factory_, keySystem_, callback_, initData);
}

void WindowsDrmSessionManager::releaseSession(const std::shared_ptr<DrmSession>& session) {
  static_cast<void>(session);
}

} // namespace coral