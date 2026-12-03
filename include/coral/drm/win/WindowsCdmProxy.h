#ifndef CORAL_PLAYBACK_DRM_WIN_WINDOWS_CDM_PROXY_H
#define CORAL_PLAYBACK_DRM_WIN_WINDOWS_CDM_PROXY_H

#if defined(_WIN32)

#include <mfcontentdecryptionmodule.h>
#include <mfidl.h>

#include <cstdint>
#include <map>
#include <mutex>

namespace coral {

/**
 * The protected-topology bridge for an IMFContentDecryptionModule.
 *
 * <p>Mirrors Chromium's MediaFoundationCdmProxy: the CDM owns IMFTrustedInput, and
 * the proxy returns the IMFInputTrustAuthority for one stream, keeps it alive, and
 * processes the content enablers that the Media Engine raises during protected
 * playback. The output of GetInputTrustAuthority must be an IUnknown** because the
 * ITA may expose a different vtable; narrowing it to IMFInputTrustAuthority** is
 * undefined.
 */
class WindowsCdmProxy final {
public:
  explicit WindowsCdmProxy(IMFContentDecryptionModule* module,
      IMFTrustedInput* trustedInput = nullptr);
  ~WindowsCdmProxy();

  WindowsCdmProxy(const WindowsCdmProxy&) = delete;
  WindowsCdmProxy& operator=(const WindowsCdmProxy&) = delete;

  HRESULT GetPMPServer(REFIID riid, void** result);
  HRESULT GetInputTrustAuthority(uint32_t streamId, uint32_t streamCount,
      const uint8_t* contentInitData, uint32_t contentInitDataSize,
      REFIID riid, IUnknown** result);

  /** Records the last key ID of a stream so a resumed CDM can prefetch it. */
  HRESULT SetLastKeyId(uint32_t streamId, REFGUID keyId);

  /** Drops cached ITAs so a resumed source obtains fresh ones from the CDM. */
  HRESULT RefreshTrustedInput();

  /** Lets the CDM answer an IMFContentEnabler raised by the Media Engine. */
  HRESULT ProcessContentEnabler(IUnknown* request, IMFAsyncResult* result);

  /** Called after DRM_E_TEE_INVALID_HWDRM_STATE (sleep, GPU reset, ...). */
  void OnHardwareContextReset();

  void Reset();

private:
  IMFContentDecryptionModule* module_;
  IMFTrustedInput* trustedInput_ = nullptr;
  std::map<uint32_t, IMFInputTrustAuthority*> authorities_;
  std::map<uint32_t, GUID> lastKeyIds_;
  std::mutex mutex_;
};

} // namespace coral

#endif // _WIN32
#endif // CORAL_PLAYBACK_DRM_WIN_WINDOWS_CDM_PROXY_H
