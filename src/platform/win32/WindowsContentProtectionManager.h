#ifndef CORAL_PLAYBACK_WIN32_WINDOWS_CONTENT_PROTECTION_MANAGER_H
#define CORAL_PLAYBACK_WIN32_WINDOWS_CONTENT_PROTECTION_MANAGER_H

#if defined(_WIN32)

#include <coral/drm/win/WindowsCdmProxy.h>

#include <mfidl.h>
#include <windows.media.protection.h>
#include <wrl/client.h>
#include <wrl/implements.h>

namespace coral {

/**
 * The Media Engine content-protection manager.
 *
 * <p>Implements both interfaces required by
 * IMFMediaEngineProtectedContent::SetContentProtectionManager: IMFContentProtectionManager
 * forwards a content enabler to the CDM proxy (which calls
 * IMFContentDecryptionModule::SetContentEnabler), and IMediaProtectionManager supplies the CDM's
 * PMP server from get_Properties() under the undocumented
 * "Windows.Media.Protection.MediaProtectionPMPServer" key.
 */
class WindowsContentProtectionManager final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::RuntimeClassType::WinRtClassicComMix |
              Microsoft::WRL::RuntimeClassType::InhibitRoOriginateError>,
          IMFContentProtectionManager,
          ABI::Windows::Media::Protection::IMediaProtectionManager> {
public:
  HRESULT RuntimeClassInitialize();
  HRESULT SetCdmProxy(WindowsCdmProxy* proxy);
  void Shutdown();

  HRESULT STDMETHODCALLTYPE BeginEnableContent(IMFActivate* enablerActivate,
      IMFTopology* topology, IMFAsyncCallback* callback, IUnknown* state) override;
  HRESULT STDMETHODCALLTYPE EndEnableContent(IMFAsyncResult* result) override;

  HRESULT STDMETHODCALLTYPE add_ServiceRequested(
      ABI::Windows::Media::Protection::IServiceRequestedEventHandler* handler,
      EventRegistrationToken* cookie) override;
  HRESULT STDMETHODCALLTYPE remove_ServiceRequested(EventRegistrationToken cookie) override;
  HRESULT STDMETHODCALLTYPE add_RebootNeeded(
      ABI::Windows::Media::Protection::IRebootNeededEventHandler* handler,
      EventRegistrationToken* cookie) override;
  HRESULT STDMETHODCALLTYPE remove_RebootNeeded(EventRegistrationToken cookie) override;
  HRESULT STDMETHODCALLTYPE add_ComponentLoadFailed(
      ABI::Windows::Media::Protection::IComponentLoadFailedEventHandler* handler,
      EventRegistrationToken* cookie) override;
  HRESULT STDMETHODCALLTYPE remove_ComponentLoadFailed(EventRegistrationToken cookie) override;
  HRESULT STDMETHODCALLTYPE get_Properties(
      ABI::Windows::Foundation::Collections::IPropertySet** properties) override;

private:
  WindowsCdmProxy* proxy_ = nullptr;
  Microsoft::WRL::ComPtr<ABI::Windows::Foundation::Collections::IPropertySet> properties_;
};

} // namespace coral

#endif // _WIN32
#endif //CORAL_PLAYBACK_WIN32_WINDOWS_CONTENT_PROTECTION_MANAGER_H