// Shared constants between the APO DLL and the aeq.exe tool/service.
#pragma once

#include <windows.h>

#include <string>

namespace aeqwin {

// One COM class per effect slot, so an APO instance knows where it sits in
// the endpoint's chain (and which vendor APO it wraps, if any).
enum class Slot { SFX = 0, MFX = 1, EFX = 2 };

// {1CCAD4F9-AE12-4E25-848A-C709FD588C89}
inline constexpr CLSID CLSID_AeqSFX = {0x1ccad4f9, 0xae12, 0x4e25, {0x84, 0x8a, 0xc7, 0x09, 0xfd, 0x58, 0x8c, 0x89}};
// {D8F47E72-3E4B-4479-9792-009CFAC49A56}
inline constexpr CLSID CLSID_AeqMFX = {0xd8f47e72, 0x3e4b, 0x4479, {0x97, 0x92, 0x00, 0x9c, 0xfa, 0xc4, 0x9a, 0x56}};
// {FBA3D6B7-496D-49B8-85A8-66411B28A05C}
inline constexpr CLSID CLSID_AeqEFX = {0xfba3d6b7, 0x496d, 0x49b8, {0x85, 0xa8, 0x66, 0x41, 0x1b, 0x28, 0xa0, 0x5c}};

inline constexpr const wchar_t* kClsidStrSFX = L"{1CCAD4F9-AE12-4E25-848A-C709FD588C89}";
inline constexpr const wchar_t* kClsidStrMFX = L"{D8F47E72-3E4B-4479-9792-009CFAC49A56}";
inline constexpr const wchar_t* kClsidStrEFX = L"{FBA3D6B7-496D-49B8-85A8-66411B28A05C}";

inline const wchar_t* slotName(Slot s) {
    switch (s) {
        case Slot::SFX: return L"SFX";
        case Slot::MFX: return L"MFX";
        case Slot::EFX: return L"EFX";
    }
    return L"?";
}

inline const wchar_t* slotClsidStr(Slot s) {
    switch (s) {
        case Slot::SFX: return kClsidStrSFX;
        case Slot::MFX: return kClsidStrMFX;
        case Slot::EFX: return kClsidStrEFX;
    }
    return kClsidStrMFX;
}

// Our own state: HKLM\SOFTWARE\Audio_EQ\Endpoints\{endpoint-guid}
//   Name            REG_SZ    "Speakers (Realtek(R) Audio)"
//   ProcessSlot     REG_DWORD slot whose instance runs the DSP (others pass through)
//   Child_SFX/MFX/EFX REG_SZ  CLSID of the vendor APO we wrapped in that slot
//   Backup\<value>  original FxProperties values (restored on uninstall)
inline constexpr const wchar_t* kOurKey = L"SOFTWARE\\Audio_EQ";
inline constexpr const wchar_t* kOurEndpointsKey = L"SOFTWARE\\Audio_EQ\\Endpoints";

inline constexpr const wchar_t* kRenderKey =
    L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\MMDevices\\Audio\\Render";

// FxProperties value names (property keys stored as "{fmtid},pid").
#define AEQ_FX_FMTID L"{d04e05a6-594b-4fb6-a80d-01af5eed7d1d}"
inline constexpr const wchar_t* kFxSfx = AEQ_FX_FMTID L",1";            // legacy pre-mix
inline constexpr const wchar_t* kFxMfx = AEQ_FX_FMTID L",2";            // legacy post-mix
inline constexpr const wchar_t* kFxEfx = AEQ_FX_FMTID L",7";            // legacy endpoint
inline constexpr const wchar_t* kFxCompositeSfx = AEQ_FX_FMTID L",13";  // multi-sz
inline constexpr const wchar_t* kFxCompositeMfx = AEQ_FX_FMTID L",14";
inline constexpr const wchar_t* kFxCompositeEfx = AEQ_FX_FMTID L",15";
// PKEY_AudioEndpoint_Disable_SysFx — "Audio enhancements" switch.
inline constexpr const wchar_t* kDisableSysFx = L"{1da5d803-d492-4edd-8c23-e0c0ffee7f0e},5";

// Endpoint Properties value names.
inline constexpr const wchar_t* kPropDeviceDesc = L"{a45c254e-df1c-4efd-8020-67d146a850e0},2";      // "Speakers"
inline constexpr const wchar_t* kPropInterfaceName = L"{b3f8fa53-0004-438e-9003-51a46e139bfc},6";  // "Realtek(R) Audio"

// Device states (DEVICE_STATE_*).
inline constexpr DWORD kStateActive = 0x1;
inline constexpr DWORD kStateDisabled = 0x2;
inline constexpr DWORD kStateNotPresent = 0x4;
inline constexpr DWORD kStateUnplugged = 0x8;

// C:\ProgramData\Audio_EQ
inline std::wstring dataDir() {
    wchar_t buf[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"ProgramData", buf, MAX_PATH);
    std::wstring base = (n > 0 && n < MAX_PATH) ? std::wstring(buf, n) : L"C:\\ProgramData";
    return base + L"\\Audio_EQ";
}

inline std::wstring devicesDir() { return dataDir() + L"\\devices"; }

// Profile for one endpoint: C:\ProgramData\Audio_EQ\devices\{guid}.txt
inline std::wstring deviceProfilePath(const std::wstring& endpointGuid) {
    return devicesDir() + L"\\" + endpointGuid + L".txt";
}

// Used when an endpoint has no profile of its own yet.
inline std::wstring defaultProfilePath() { return dataDir() + L"\\default.txt"; }

}  // namespace aeqwin
