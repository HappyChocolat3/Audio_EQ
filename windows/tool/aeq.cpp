// aeq.exe — Audio_EQ command line tool and background service.
//
//   aeq list                         show playback devices and their state
//   aeq setup                        attach to all devices + install the service   (admin)
//   aeq remove                       detach everywhere + remove the service        (admin)
//   aeq attach <device|all> [--slot sfx|mfx|efx] [--no-restart]                    (admin)
//   aeq detach <device|all> [--no-restart]                                         (admin)
//   aeq profile <device> <file>      set a device's profile (AutoEQ files work)
//   aeq show <device>                print a device's current profile
//   aeq bypass <device> on|off       turn processing off/on for a device
//   aeq presets                      list built-in presets
//   aeq preset <device> <name>       apply a built-in preset
//   aeq restart-audio                restart Windows Audio                         (admin)
//   aeq watch                        run the device watcher in this console        (admin)
//   aeq service                      (used by the service manager)
#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

#include "aeq/profile.h"
#include "endpoints.h"
#include "reg.h"

using namespace aeqwin;

namespace {

constexpr const wchar_t* kServiceName = L"AudioEQ";

void out(const std::wstring& s) {
    const std::string u = toUtf8(s);
    std::fwrite(u.data(), 1, u.size(), stdout);
    std::fflush(stdout);
}

void err(const std::wstring& s) {
    const std::string u = toUtf8(s);
    std::fwrite(u.data(), 1, u.size(), stderr);
    std::fflush(stderr);
}

bool isAdmin() {
    BOOL member = FALSE;
    SID_IDENTIFIER_AUTHORITY nt = SECURITY_NT_AUTHORITY;
    PSID admins = nullptr;
    if (AllocateAndInitializeSid(&nt, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0,
                                 &admins)) {
        CheckTokenMembership(nullptr, admins, &member);
        FreeSid(admins);
    }
    return member != FALSE;
}

bool requireAdmin() {
    if (isAdmin()) {
        enableRegistryPrivileges();
        return true;
    }
    err(L"This command needs administrator rights (run the terminal as administrator).\n");
    return false;
}

std::wstring errorText(LSTATUS st) {
    wchar_t* msg = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, static_cast<DWORD>(st), 0, reinterpret_cast<wchar_t*>(&msg), 0, nullptr);
    std::wstring s = msg ? msg : L"error " + std::to_wstring(st);
    if (msg) LocalFree(msg);
    while (!s.empty() && (s.back() == L'\n' || s.back() == L'\r')) s.pop_back();
    return s;
}

bool fileExists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

// Exactly one device, or print the candidates.
bool pickOne(const std::wstring& selector, Endpoint& ep) {
    auto list = selectEndpoints(selector, true);
    if (list.size() == 1) {
        ep = list[0];
        return true;
    }
    if (list.empty()) {
        err(L"No device matches \"" + selector + L"\". See: aeq list\n");
    } else {
        err(L"\"" + selector + L"\" matches several devices — be more specific or use the GUID:\n");
        for (const auto& e : list) err(L"  " + e.guid + L"  " + e.name + L"\n");
    }
    return false;
}

bool autoRestartEnabled() {
    RegKey k;
    DWORD v = 1;
    if (k.open(HKEY_LOCAL_MACHINE, kOurKey) == ERROR_SUCCESS) k.getDword(L"AutoRestartAudio", v);
    return v != 0;
}

// --------------------------------------------------------------- commands

int cmdList() {
    const auto eps = listEndpoints();
    out(L"Playback devices:\n\n");
    for (const auto& e : eps) {
        if (e.state == kStateNotPresent) continue;
        const std::wstring prof = deviceProfilePath(e.guid);
        std::wstring profName = L"(default)";
        std::string text;
        if (readFileUtf8(prof, text)) {
            aeq::Profile p;
            if (aeq::parseProfile(text, p)) profName = fromUtf8(p.name) + (p.bypass ? L" [bypass]" : L"");
        }
        out(L"  " + e.name + L"\n");
        out(L"      " + e.guid + L"   " + stateName(e.state) + L"\n");
        out(std::wstring(L"      Audio_EQ: ") + (e.attached ? L"attached" : L"not attached") +
            (e.attached && !e.slot.empty() ? L" (" + e.slot + L")" : L"") +
            (e.attached && !e.child.empty() ? L", wraps vendor APO " + e.child : L"") + L"\n");
        out(L"      profile: " + profName + L"\n\n");
    }
    return 0;
}

int cmdAttach(const std::wstring& selector, Slot slot, bool restart) {
    if (!requireAdmin()) return 1;
    std::wstring e;
    if (!prepareDataDir(e)) err(L"warning: " + e + L"\n");
    const auto eps = selectEndpoints(selector);
    if (eps.empty()) {
        err(L"No device matches \"" + selector + L"\".\n");
        return 1;
    }
    int failed = 0;
    bool changed = false;
    for (const auto& ep : eps) {
        std::wstring log;
        const LSTATUS st = attachEndpoint(ep.guid, slot, log);
        out(ep.name + L": " + (st == ERROR_SUCCESS ? log : errorText(st) + L" — " + log));
        if (st != ERROR_SUCCESS) {
            ++failed;
            continue;
        }
        if (!ep.attached) changed = true;
        const std::wstring seeded = seedProfile(ep);
        if (!seeded.empty()) out(L"    " + seeded + L"\n");
    }
    if (changed && restart) {
        out(L"Restarting Windows Audio...\n");
        if (!restartAudioService(e)) err(e + L"\n");
    }
    return failed ? 1 : 0;
}

int cmdDetach(const std::wstring& selector, bool restart) {
    if (!requireAdmin()) return 1;
    const auto eps = selectEndpoints(selector, true);
    int failed = 0;
    bool changed = false;
    for (const auto& ep : eps) {
        if (!ep.known && !ep.attached) continue;
        std::wstring log;
        const LSTATUS st = detachEndpoint(ep.guid, log);
        out(ep.name + L": " + (st == ERROR_SUCCESS ? log : errorText(st) + L"\n"));
        if (st != ERROR_SUCCESS) ++failed;
        else changed = true;
    }
    if (changed && restart) {
        std::wstring e;
        out(L"Restarting Windows Audio...\n");
        if (!restartAudioService(e)) err(e + L"\n");
    }
    return failed ? 1 : 0;
}

int writeDeviceProfile(const Endpoint& ep, const aeq::Profile& p) {
    std::wstring e;
    CreateDirectoryW(dataDir().c_str(), nullptr);
    CreateDirectoryW(devicesDir().c_str(), nullptr);
    if (!writeFileUtf8(deviceProfilePath(ep.guid), aeq::writeProfile(p))) {
        err(L"Cannot write " + deviceProfilePath(ep.guid) + L" (was 'aeq setup' run?)\n");
        return 1;
    }
    out(ep.name + L": profile \"" + fromUtf8(p.name) + L"\" saved" +
        (ep.attached ? L" — active now.\n" : L" — device not attached yet, run 'aeq attach' as admin.\n"));
    return 0;
}

bool loadDeviceProfile(const Endpoint& ep, aeq::Profile& p) {
    std::string text;
    if (readFileUtf8(deviceProfilePath(ep.guid), text) || readFileUtf8(defaultProfilePath(), text))
        return aeq::parseProfile(text, p);
    return false;
}

int cmdProfile(const std::wstring& selector, const std::wstring& file) {
    Endpoint ep;
    if (!pickOne(selector, ep)) return 1;
    std::string text;
    if (!readFileUtf8(file, text)) {
        err(L"Cannot read " + file + L"\n");
        return 1;
    }
    aeq::Profile p;
    // Name after the file unless the file has a Name: line.
    std::wstring base = file.substr(file.find_last_of(L"\\/") + 1);
    if (base.size() > 4 && iequals(base.substr(base.size() - 4), L".txt")) base.resize(base.size() - 4);
    const std::wstring suffix = L" ParametricEQ";
    if (base.size() > suffix.size() && iequals(base.substr(base.size() - suffix.size()), suffix))
        base.resize(base.size() - suffix.size());
    p.name = toUtf8(base);
    std::vector<std::string> warnings;
    if (!aeq::parseProfile(text, p, &warnings)) {
        err(L"No usable settings in " + file + L"\n");
        return 1;
    }
    for (const auto& w : warnings) err(L"warning: " + fromUtf8(w) + L"\n");
    return writeDeviceProfile(ep, p);
}

int cmdShow(const std::wstring& selector) {
    Endpoint ep;
    if (!pickOne(selector, ep)) return 1;
    aeq::Profile p;
    if (!loadDeviceProfile(ep, p)) out(L"# no profile yet — flat\n");
    out(fromUtf8(aeq::writeProfile(p)));
    return 0;
}

int cmdBypass(const std::wstring& selector, const std::wstring& onoff) {
    Endpoint ep;
    if (!pickOne(selector, ep)) return 1;
    aeq::Profile p;
    loadDeviceProfile(ep, p);
    p.bypass = iequals(onoff, L"on");
    return writeDeviceProfile(ep, p);
}

int cmdPreset(const std::wstring& selector, const std::wstring& name) {
    Endpoint ep;
    if (!pickOne(selector, ep)) return 1;
    for (const auto& p : aeq::builtinPresets())
        if (iequals(fromUtf8(p.name), name)) return writeDeviceProfile(ep, p);
    err(L"Unknown preset \"" + name + L"\". See: aeq presets\n");
    return 1;
}

int cmdPresets() {
    for (const auto& p : aeq::builtinPresets()) out(fromUtf8(p.name) + L"\n");
    return 0;
}

// ----------------------------------------------------------- device watch

// One pass: attach to every usable endpoint we're not on yet (new device,
// fresh BT pairing, or a driver update that wiped our registration).
// Returns true if anything changed.
bool scanOnce(bool verbose) {
    bool changed = false;
    for (const auto& ep : listEndpoints()) {
        if (ep.state != kStateActive && ep.state != kStateUnplugged) continue;
        if (ep.attached) continue;
        std::wstring log;
        const LSTATUS st = attachEndpoint(ep.guid, Slot::MFX, log);
        if (verbose) out(ep.name + L": " + (st == ERROR_SUCCESS ? log : errorText(st) + L"\n"));
        if (st == ERROR_SUCCESS) {
            changed = true;
            const std::wstring seeded = seedProfile(ep);
            if (verbose && !seeded.empty()) out(L"    " + seeded + L"\n");
        }
    }
    return changed;
}

void watchLoop(HANDLE stopEvent, bool verbose) {
    enableRegistryPrivileges();
    std::wstring e;
    prepareDataDir(e);

    RegKey render;
    render.open(HKEY_LOCAL_MACHINE, kRenderKey, KEY_NOTIFY | KEY_READ);
    HANDLE changeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    if (scanOnce(verbose) && autoRestartEnabled()) restartAudioService(e);

    for (;;) {
        if (render) RegNotifyChangeKeyValue(render.get(), TRUE, REG_NOTIFY_CHANGE_NAME | REG_NOTIFY_CHANGE_LAST_SET,
                                            changeEvent, TRUE);
        HANDLE hs[2] = {stopEvent, changeEvent};
        // Also rescan every minute in case a notification was missed.
        const DWORD r = WaitForMultipleObjects(2, hs, FALSE, 60000);
        if (r == WAIT_OBJECT_0) break;
        // Debounce: pairing a BT device writes dozens of values in a burst.
        while (WaitForSingleObject(changeEvent, 1500) == WAIT_OBJECT_0) {
            if (render) RegNotifyChangeKeyValue(render.get(), TRUE,
                                                REG_NOTIFY_CHANGE_NAME | REG_NOTIFY_CHANGE_LAST_SET, changeEvent, TRUE);
        }
        if (WaitForSingleObject(stopEvent, 0) == WAIT_OBJECT_0) break;
        if (scanOnce(verbose) && autoRestartEnabled()) {
            if (verbose) out(L"Restarting Windows Audio...\n");
            restartAudioService(e);
        }
    }
    CloseHandle(changeEvent);
}

// ---------------------------------------------------------------- service

SERVICE_STATUS_HANDLE g_statusHandle = nullptr;
SERVICE_STATUS g_status{};
HANDLE g_stopEvent = nullptr;

void setStatus(DWORD state) {
    g_status.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    g_status.dwCurrentState = state;
    g_status.dwControlsAccepted = state == SERVICE_RUNNING ? SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN : 0;
    g_status.dwWin32ExitCode = NO_ERROR;
    SetServiceStatus(g_statusHandle, &g_status);
}

DWORD WINAPI serviceCtrl(DWORD ctrl, DWORD, LPVOID, LPVOID) {
    if (ctrl == SERVICE_CONTROL_STOP || ctrl == SERVICE_CONTROL_SHUTDOWN) {
        setStatus(SERVICE_STOP_PENDING);
        SetEvent(g_stopEvent);
        return NO_ERROR;
    }
    return ctrl == SERVICE_CONTROL_INTERROGATE ? NO_ERROR : ERROR_CALL_NOT_IMPLEMENTED;
}

void WINAPI serviceMain(DWORD, LPWSTR*) {
    g_statusHandle = RegisterServiceCtrlHandlerExW(kServiceName, serviceCtrl, nullptr);
    if (!g_statusHandle) return;
    g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    setStatus(SERVICE_RUNNING);
    watchLoop(g_stopEvent, false);
    setStatus(SERVICE_STOPPED);
}

int installService() {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    const std::wstring cmd = L"\"" + std::wstring(path) + L"\" service";
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CREATE_SERVICE);
    if (!scm) {
        err(L"Cannot open service manager.\n");
        return 1;
    }
    SC_HANDLE svc = CreateServiceW(scm, kServiceName, L"Audio_EQ device watcher", SERVICE_ALL_ACCESS,
                                   SERVICE_WIN32_OWN_PROCESS, SERVICE_AUTO_START, SERVICE_ERROR_NORMAL, cmd.c_str(),
                                   nullptr, nullptr, nullptr, nullptr, nullptr);
    if (!svc && GetLastError() == ERROR_SERVICE_EXISTS) {
        svc = OpenServiceW(scm, kServiceName, SERVICE_ALL_ACCESS);
        if (svc)
            ChangeServiceConfigW(svc, SERVICE_NO_CHANGE, SERVICE_AUTO_START, SERVICE_NO_CHANGE, cmd.c_str(), nullptr,
                                 nullptr, nullptr, nullptr, nullptr, nullptr);
    }
    if (!svc) {
        err(L"Cannot create service: " + errorText(GetLastError()) + L"\n");
        CloseServiceHandle(scm);
        return 1;
    }
    SERVICE_DESCRIPTIONW desc{const_cast<wchar_t*>(
        L"Attaches Audio_EQ to new playback devices (Bluetooth pairing, USB, driver updates).")};
    ChangeServiceConfig2W(svc, SERVICE_CONFIG_DESCRIPTION, &desc);
    // Restart automatically if it ever crashes.
    SC_ACTION actions[2] = {{SC_ACTION_RESTART, 5000}, {SC_ACTION_RESTART, 30000}};
    SERVICE_FAILURE_ACTIONSW fa{86400, nullptr, nullptr, 2, actions};
    ChangeServiceConfig2W(svc, SERVICE_CONFIG_FAILURE_ACTIONS, &fa);
    StartServiceW(svc, 0, nullptr);
    out(L"Service \"AudioEQ\" installed and started.\n");
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return 0;
}

void removeService() {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) return;
    SC_HANDLE svc = OpenServiceW(scm, kServiceName, SERVICE_STOP | DELETE | SERVICE_QUERY_STATUS);
    if (svc) {
        SERVICE_STATUS ss{};
        ControlService(svc, SERVICE_CONTROL_STOP, &ss);
        for (int i = 0; i < 50 && QueryServiceStatus(svc, &ss) && ss.dwCurrentState != SERVICE_STOPPED; ++i)
            Sleep(100);
        DeleteService(svc);
        out(L"Service removed.\n");
        CloseServiceHandle(svc);
    }
    CloseServiceHandle(scm);
}

void usage() {
    out(L"Audio_EQ — per-device equalizer for Windows\n\n"
        L"  aeq list                          playback devices and their state\n"
        L"  aeq setup                         attach to all devices + install service  (admin)\n"
        L"  aeq remove                        undo everything                          (admin)\n"
        L"  aeq attach <device|all> [--slot sfx|mfx|efx] [--no-restart]           (admin)\n"
        L"  aeq detach <device|all> [--no-restart]                                (admin)\n"
        L"  aeq profile <device> <file.txt>   set profile (AutoEQ ParametricEQ.txt works)\n"
        L"  aeq preset <device> <name>        apply a built-in preset\n"
        L"  aeq presets                       list built-in presets\n"
        L"  aeq show <device>                 print a device's profile\n"
        L"  aeq bypass <device> on|off        turn processing off/on\n"
        L"  aeq restart-audio                 restart Windows Audio                    (admin)\n"
        L"  aeq watch                         run the device watcher in this console   (admin)\n\n"
        L"<device> is part of the name shown by 'aeq list' (e.g. \"Stage\", \"Headphones\") or its GUID.\n");
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::vector<std::wstring> args(argv + 1, argv + argc);
    bool restart = true;
    Slot slot = Slot::MFX;
    for (std::size_t i = 0; i < args.size();) {
        if (args[i] == L"--no-restart") {
            restart = false;
            args.erase(args.begin() + i);
        } else if (args[i] == L"--slot" && i + 1 < args.size()) {
            const std::wstring s = toLower(args[i + 1]);
            slot = s == L"sfx" ? Slot::SFX : s == L"efx" ? Slot::EFX : Slot::MFX;
            args.erase(args.begin() + i, args.begin() + i + 2);
        } else {
            ++i;
        }
    }
    if (args.empty()) {
        usage();
        return 0;
    }
    const std::wstring cmd = toLower(args[0]);
    auto need = [&](std::size_t n) {
        if (args.size() >= n + 1) return true;
        usage();
        return false;
    };

    if (cmd == L"service") {
        SERVICE_TABLE_ENTRYW table[] = {{const_cast<wchar_t*>(kServiceName), serviceMain}, {nullptr, nullptr}};
        return StartServiceCtrlDispatcherW(table) ? 0 : 1;
    }
    if (cmd == L"list") return cmdList();
    if (cmd == L"presets") return cmdPresets();
    if (cmd == L"attach") return need(1) ? cmdAttach(args[1], slot, restart) : 1;
    if (cmd == L"detach") return need(1) ? cmdDetach(args[1], restart) : 1;
    if (cmd == L"profile") return need(2) ? cmdProfile(args[1], args[2]) : 1;
    if (cmd == L"preset") return need(2) ? cmdPreset(args[1], args[2]) : 1;
    if (cmd == L"show") return need(1) ? cmdShow(args[1]) : 1;
    if (cmd == L"bypass") return need(2) ? cmdBypass(args[1], args[2]) : 1;
    if (cmd == L"setup") {
        if (!requireAdmin()) return 1;
        const int r = cmdAttach(L"all", slot, restart);
        return installService() | r;
    }
    if (cmd == L"remove") {
        if (!requireAdmin()) return 1;
        removeService();
        return cmdDetach(L"all", restart);
    }
    if (cmd == L"restart-audio") {
        if (!requireAdmin()) return 1;
        std::wstring e;
        if (!restartAudioService(e)) {
            err(e + L"\n");
            return 1;
        }
        out(L"Windows Audio restarted.\n");
        return 0;
    }
    if (cmd == L"watch") {
        if (!requireAdmin()) return 1;
        out(L"Watching for new playback devices. Ctrl+C to stop.\n");
        HANDLE never = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        watchLoop(never, true);
        return 0;
    }
    usage();
    return 1;
}
