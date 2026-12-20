// Endpoint discovery and APO (de)installation — the heart of aeq.exe.
#pragma once

#include <windows.h>

#include <string>
#include <vector>

#include "aeq_win.h"

namespace aeqwin {

struct Endpoint {
    std::wstring guid;       // "{...}" lower-case, = registry key name
    std::wstring name;       // "Speakers (Realtek(R) Audio)"
    DWORD state = 0;         // DEVICE_STATE_*
    bool attached = false;   // our CLSID is in its FxProperties
    bool known = false;      // we have state for it (attached before)
    std::wstring slot;       // processing slot if known
    std::wstring child;      // wrapped vendor APO CLSID, if any
};

// Enable SeBackup/SeRestore so MMDevices keys can be written regardless of ACL.
bool enableRegistryPrivileges();

std::vector<Endpoint> listEndpoints();

std::wstring stateName(DWORD state);

// Returns ERROR_SUCCESS or a Win32 error. `details` receives a human-readable log.
LSTATUS attachEndpoint(const std::wstring& guid, Slot slot, std::wstring& details);
LSTATUS detachEndpoint(const std::wstring& guid, std::wstring& details);

// Give a newly seen endpoint a profile: copy from an endpoint with the same
// name (BT devices get a fresh GUID on re-pairing) or pick a built-in preset
// whose name matches (e.g. "Creative Stage SE"). Returns what was done.
std::wstring seedProfile(const Endpoint& ep);

// Create C:\ProgramData\Audio_EQ with an ACL that lets audiodg (LocalService)
// read and normal users edit profiles.
bool prepareDataDir(std::wstring& error);

// Stop + start the Windows Audio service so new FxProperties are picked up.
bool restartAudioService(std::wstring& error);

// Match a user-supplied selector ("all", part of a name, or a GUID).
std::vector<Endpoint> selectEndpoints(const std::wstring& selector, bool includeInactive = false);

}  // namespace aeqwin
