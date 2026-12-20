#include "endpoints.h"

#include <aclapi.h>
#include <sddl.h>

#include <algorithm>

#include "aeq/profile.h"
#include "reg.h"

namespace aeqwin {

namespace {

const wchar_t* kFxValues[] = {kFxSfx, kFxMfx, kFxEfx, kFxCompositeSfx, kFxCompositeMfx, kFxCompositeEfx, kDisableSysFx};

const wchar_t* legacyValue(Slot s) {
    switch (s) {
        case Slot::SFX: return kFxSfx;
        case Slot::MFX: return kFxMfx;
        case Slot::EFX: return kFxEfx;
    }
    return kFxMfx;
}

const wchar_t* compositeValue(Slot s) {
    switch (s) {
        case Slot::SFX: return kFxCompositeSfx;
        case Slot::MFX: return kFxCompositeMfx;
        case Slot::EFX: return kFxCompositeEfx;
    }
    return kFxCompositeMfx;
}

bool isOurs(const std::wstring& clsid) {
    return iequals(clsid, kClsidStrSFX) || iequals(clsid, kClsidStrMFX) || iequals(clsid, kClsidStrEFX);
}

std::wstring endpointPath(const std::wstring& guid) { return std::wstring(kRenderKey) + L"\\" + guid; }
std::wstring ourPath(const std::wstring& guid) { return std::wstring(kOurEndpointsKey) + L"\\" + guid; }

bool fxHasOurs(const RegKey& fx) {
    for (const wchar_t* v : {kFxSfx, kFxMfx, kFxEfx}) {
        std::wstring s;
        if (fx.getString(v, s) && isOurs(s)) return true;
    }
    for (const wchar_t* v : {kFxCompositeSfx, kFxCompositeMfx, kFxCompositeEfx}) {
        std::vector<std::wstring> list;
        if (fx.getMultiString(v, list))
            for (const auto& s : list)
                if (isOurs(s)) return true;
    }
    return false;
}

std::wstring readName(const std::wstring& guid) {
    RegKey props;
    if (props.open(HKEY_LOCAL_MACHINE, endpointPath(guid) + L"\\Properties") != ERROR_SUCCESS) return guid;
    std::wstring desc, iface;
    props.getString(kPropDeviceDesc, desc);
    props.getString(kPropInterfaceName, iface);
    if (desc.empty() && iface.empty()) return guid;
    if (iface.empty()) return desc;
    if (desc.empty()) return iface;
    return desc + L" (" + iface + L")";
}

bool fileExists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

bool enablePrivilege(HANDLE token, const wchar_t* name) {
    TOKEN_PRIVILEGES tp{};
    tp.PrivilegeCount = 1;
    if (!LookupPrivilegeValueW(nullptr, name, &tp.Privileges[0].Luid)) return false;
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    return AdjustTokenPrivileges(token, FALSE, &tp, sizeof tp, nullptr, nullptr) &&
           GetLastError() == ERROR_SUCCESS;
}

}  // namespace

bool enableRegistryPrivileges() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) return false;
    const bool ok = enablePrivilege(token, SE_BACKUP_NAME) && enablePrivilege(token, SE_RESTORE_NAME);
    CloseHandle(token);
    return ok;
}

std::wstring stateName(DWORD s) {
    switch (s) {
        case kStateActive: return L"active";
        case kStateDisabled: return L"disabled";
        case kStateNotPresent: return L"not present";
        case kStateUnplugged: return L"unplugged";
    }
    return L"state " + std::to_wstring(s);
}

std::vector<Endpoint> listEndpoints() {
    std::vector<Endpoint> out;
    RegKey render;
    if (render.open(HKEY_LOCAL_MACHINE, kRenderKey) != ERROR_SUCCESS) return out;
    for (const auto& key : render.subkeys()) {
        Endpoint e;
        e.guid = toLower(key);
        RegKey ep;
        if (ep.open(HKEY_LOCAL_MACHINE, endpointPath(e.guid)) != ERROR_SUCCESS) continue;
        ep.getDword(L"DeviceState", e.state);
        e.name = readName(e.guid);
        RegKey fx;
        if (fx.open(HKEY_LOCAL_MACHINE, endpointPath(e.guid) + L"\\FxProperties") == ERROR_SUCCESS)
            e.attached = fxHasOurs(fx);
        RegKey ours;
        if (ours.open(HKEY_LOCAL_MACHINE, ourPath(e.guid)) == ERROR_SUCCESS) {
            e.known = true;
            DWORD slot = 0;
            if (ours.getDword(L"ProcessSlot", slot)) e.slot = slotName(static_cast<Slot>(slot));
            for (Slot s : {Slot::SFX, Slot::MFX, Slot::EFX}) {
                std::wstring c;
                if (ours.getString((std::wstring(L"Child_") + slotName(s)).c_str(), c)) e.child = c;
            }
        }
        out.push_back(std::move(e));
    }
    // Active first, then by name.
    std::sort(out.begin(), out.end(), [](const Endpoint& a, const Endpoint& b) {
        const bool aa = a.state == kStateActive, ba = b.state == kStateActive;
        if (aa != ba) return aa;
        return a.name < b.name;
    });
    return out;
}

LSTATUS attachEndpoint(const std::wstring& guid, Slot slot, std::wstring& log) {
    RegKey fx;
    LSTATUS st = fx.create(HKEY_LOCAL_MACHINE, endpointPath(guid) + L"\\FxProperties", KEY_READ | KEY_WRITE, true);
    if (st != ERROR_SUCCESS) {
        log += L"cannot open FxProperties (run as administrator)\n";
        return st;
    }

    RegKey ours;
    st = ours.create(HKEY_LOCAL_MACHINE, ourPath(guid));
    if (st != ERROR_SUCCESS) return st;
    ours.setString(L"Name", readName(guid));

    if (fxHasOurs(fx)) {
        fx.setDword(kDisableSysFx, 0);
        log += L"already attached\n";
        return ERROR_SUCCESS;
    }

    // Back up exactly what was there (and what wasn't) so detach restores it.
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, (ourPath(guid) + L"\\Backup").c_str());
    RegKey backup;
    if ((st = backup.create(HKEY_LOCAL_MACHINE, ourPath(guid) + L"\\Backup")) != ERROR_SUCCESS) return st;
    std::vector<std::wstring> absent;
    for (const wchar_t* v : kFxValues) {
        DWORD type = 0;
        std::vector<BYTE> data;
        if (fx.getRaw(v, type, data)) backup.setRaw(v, type, data);
        else absent.emplace_back(v);
    }
    if (absent.empty()) absent.emplace_back(L"-");  // REG_MULTI_SZ can't be empty
    backup.setMultiString(L"Absent", absent);
    for (Slot s : {Slot::SFX, Slot::MFX, Slot::EFX}) ours.remove((std::wstring(L"Child_") + slotName(s)).c_str());

    const std::wstring me = slotClsidStr(slot);
    std::vector<std::wstring> list;
    std::wstring legacy;
    const bool anyComposite =
        fx.has(kFxCompositeSfx) || fx.has(kFxCompositeMfx) || fx.has(kFxCompositeEfx);

    if (fx.getMultiString(compositeValue(slot), list)) {
        // Modern driver (composite effects): just join the list, after the vendor.
        list.erase(std::remove_if(list.begin(), list.end(), [](const std::wstring& s) { return s.empty(); }),
                   list.end());
        list.push_back(me);
        st = fx.setMultiString(compositeValue(slot), list);
        log += std::wstring(L"added to composite ") + slotName(slot) + L" list\n";
    } else if (fx.getString(legacyValue(slot), legacy) && !legacy.empty()) {
        // Legacy driver APO in our slot: wrap it, our APO runs it as a child.
        ours.setString((std::wstring(L"Child_") + slotName(slot)).c_str(), legacy);
        st = fx.setString(legacyValue(slot), me);
        log += std::wstring(L"wrapping vendor ") + slotName(slot) + L" " + legacy + L"\n";
    } else if (anyComposite) {
        st = fx.setMultiString(compositeValue(slot), {me});
        log += std::wstring(L"created composite ") + slotName(slot) + L" list\n";
    } else {
        // No effects at all (typical for Bluetooth and USB class drivers).
        st = fx.setString(legacyValue(slot), me);
        if (st == ERROR_SUCCESS && slot == Slot::MFX && !fx.has(kFxSfx)) {
            // Some engine versions only build the post-mix chain when a pre-mix
            // APO exists; ours passes audio through untouched in that slot.
            fx.setString(kFxSfx, kClsidStrSFX);
        }
        log += std::wstring(L"installed as ") + slotName(slot) + L"\n";
    }
    if (st != ERROR_SUCCESS) return st;

    ours.setDword(L"ProcessSlot", static_cast<DWORD>(slot));
    fx.setDword(kDisableSysFx, 0);  // "Audio enhancements" must be on for any APO to load
    return ERROR_SUCCESS;
}

LSTATUS detachEndpoint(const std::wstring& guid, std::wstring& log) {
    RegKey backup;
    if (backup.open(HKEY_LOCAL_MACHINE, ourPath(guid) + L"\\Backup") != ERROR_SUCCESS) {
        log += L"no backup — nothing to restore\n";
        RegDeleteTreeW(HKEY_LOCAL_MACHINE, ourPath(guid).c_str());
        return ERROR_SUCCESS;
    }
    RegKey fx;
    LSTATUS st = fx.create(HKEY_LOCAL_MACHINE, endpointPath(guid) + L"\\FxProperties", KEY_READ | KEY_WRITE, true);
    if (st != ERROR_SUCCESS) {
        log += L"cannot open FxProperties (run as administrator)\n";
        return st;
    }
    std::vector<std::wstring> absent;
    backup.getMultiString(L"Absent", absent);
    for (const auto& name : backup.valueNames()) {
        if (name == L"Absent") continue;
        DWORD type = 0;
        std::vector<BYTE> data;
        if (backup.getRaw(name.c_str(), type, data)) fx.setRaw(name.c_str(), type, data);
    }
    for (const auto& name : absent)
        if (name != L"-") fx.remove(name.c_str());
    backup.close();
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, ourPath(guid).c_str());
    log += L"restored original effects\n";
    return ERROR_SUCCESS;
}

std::wstring seedProfile(const Endpoint& ep) {
    const std::wstring target = deviceProfilePath(ep.guid);
    if (fileExists(target)) return L"";

    // Same device name seen before under another GUID (BT re-pair, new USB port).
    RegKey all;
    if (all.open(HKEY_LOCAL_MACHINE, kOurEndpointsKey) == ERROR_SUCCESS) {
        for (const auto& other : all.subkeys()) {
            const std::wstring og = toLower(other);
            if (og == ep.guid) continue;
            RegKey k;
            std::wstring name;
            if (k.open(HKEY_LOCAL_MACHINE, ourPath(og)) != ERROR_SUCCESS || !k.getString(L"Name", name)) continue;
            if (!iequals(name, ep.name)) continue;
            const std::wstring src = deviceProfilePath(og);
            if (fileExists(src) && CopyFileW(src.c_str(), target.c_str(), TRUE))
                return L"copied profile from earlier " + name;
        }
    }

    // A built-in preset made for this device.
    const std::wstring lname = toLower(ep.name);
    for (const auto& p : aeq::builtinPresets()) {
        const std::wstring pname = toLower(fromUtf8(p.name));
        // "Creative Stage SE" -> match on "stage se"
        const std::wstring key = pname.rfind(L"creative ", 0) == 0 ? pname.substr(9) : pname;
        if (key.size() >= 5 && lname.find(key) != std::wstring::npos) {
            if (writeFileUtf8(target, aeq::writeProfile(p))) return L"applied preset " + fromUtf8(p.name);
        }
    }
    return L"";
}

bool prepareDataDir(std::wstring& error) {
    const std::wstring dir = dataDir();
    CreateDirectoryW(dir.c_str(), nullptr);
    CreateDirectoryW(devicesDir().c_str(), nullptr);
    if (!fileExists(devicesDir())) {
        error = L"cannot create " + devicesDir();
        return false;
    }
    // SYSTEM, Administrators: full; Users: modify; LocalService (audiodg) and
    // AppContainers: read.
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:PAI(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1301bf;;;BU)(A;OICI;FR;;;LS)(A;OICI;FR;;;AC)",
            SDDL_REVISION_1, &sd, nullptr)) {
        error = L"bad security descriptor";
        return false;
    }
    BOOL present = FALSE, defaulted = FALSE;
    PACL dacl = nullptr;
    GetSecurityDescriptorDacl(sd, &present, &dacl, &defaulted);
    const DWORD r = SetNamedSecurityInfoW(const_cast<wchar_t*>(dir.c_str()), SE_FILE_OBJECT,
                                          DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, nullptr,
                                          nullptr, dacl, nullptr);
    LocalFree(sd);
    if (r != ERROR_SUCCESS) {
        error = L"cannot set permissions on " + dir + L" (error " + std::to_wstring(r) + L")";
        return false;
    }
    return true;
}

bool restartAudioService(std::wstring& error) {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) { error = L"cannot open service manager"; return false; }
    SC_HANDLE svc = OpenServiceW(scm, L"Audiosrv", SERVICE_STOP | SERVICE_START | SERVICE_QUERY_STATUS);
    if (!svc) {
        CloseServiceHandle(scm);
        error = L"cannot open Audiosrv (run as administrator)";
        return false;
    }
    SERVICE_STATUS ss{};
    ControlService(svc, SERVICE_CONTROL_STOP, &ss);
    for (int i = 0; i < 100; ++i) {
        if (!QueryServiceStatus(svc, &ss) || ss.dwCurrentState == SERVICE_STOPPED) break;
        Sleep(100);
    }
    bool ok = StartServiceW(svc, 0, nullptr) || GetLastError() == ERROR_SERVICE_ALREADY_RUNNING;
    if (!ok) error = L"Audiosrv failed to start (error " + std::to_wstring(GetLastError()) + L")";
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return ok;
}

std::vector<Endpoint> selectEndpoints(const std::wstring& selector, bool includeInactive) {
    std::vector<Endpoint> out;
    const std::wstring sel = toLower(selector);
    for (auto& e : listEndpoints()) {
        const bool usable = e.state == kStateActive || e.state == kStateUnplugged;
        if (!usable && !includeInactive) continue;
        if (sel == L"all" || e.guid == sel || e.guid == L"{" + sel + L"}" ||
            toLower(e.name).find(sel) != std::wstring::npos)
            out.push_back(e);
    }
    return out;
}

}  // namespace aeqwin
