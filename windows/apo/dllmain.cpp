// COM plumbing: class factory, DllGetClassObject, (un)registration.
#include <windows.h>
#include <olectl.h>

#include <atomic>
#include <new>
#include <string>

#include "aeq_apo.h"
#include "reg.h"

std::atomic<long> g_objects{0};
static std::atomic<long> g_locks{0};
static HMODULE g_module = nullptr;

using namespace aeqwin;

namespace {

class Factory final : public IClassFactory {
public:
    explicit Factory(Slot s) : slot_(s) {}
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IClassFactory)) {
            *ppv = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG r = --refs_;
        if (r == 0) delete this;
        return r;
    }
    STDMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** ppv) override {
        if (outer) return CLASS_E_NOAGGREGATION;
        return createApo(slot_, riid, ppv);
    }
    STDMETHODIMP LockServer(BOOL lock) override {
        lock ? ++g_locks : --g_locks;
        return S_OK;
    }

private:
    std::atomic<ULONG> refs_{1};
    Slot slot_;
};

struct ClassInfo {
    const CLSID* clsid;
    const wchar_t* clsidStr;
    Slot slot;
    const wchar_t* name;
};

const ClassInfo kClasses[] = {
    {&CLSID_AeqSFX, kClsidStrSFX, Slot::SFX, L"Audio_EQ (pre-mix)"},
    {&CLSID_AeqMFX, kClsidStrMFX, Slot::MFX, L"Audio_EQ (post-mix)"},
    {&CLSID_AeqEFX, kClsidStrEFX, Slot::EFX, L"Audio_EQ (endpoint)"},
};

std::wstring guidString(const GUID& g) {
    wchar_t buf[64];
    StringFromGUID2(g, buf, 64);
    return buf;
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = module;
        DisableThreadLibraryCalls(module);
    }
    return TRUE;
}

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID* ppv) {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    for (const auto& c : kClasses) {
        if (IsEqualCLSID(rclsid, *c.clsid)) {
            auto* f = new (std::nothrow) Factory(c.slot);
            if (!f) return E_OUTOFMEMORY;
            const HRESULT hr = f->QueryInterface(riid, ppv);
            f->Release();
            return hr;
        }
    }
    return CLASS_E_CLASSNOTAVAILABLE;
}

STDAPI DllCanUnloadNow() { return (g_objects == 0 && g_locks == 0) ? S_OK : S_FALSE; }

STDAPI DllRegisterServer() {
    wchar_t path[MAX_PATH];
    const DWORD n = GetModuleFileNameW(g_module, path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return SELFREG_E_CLASS;
    const std::wstring apoIid = guidString(__uuidof(IAudioProcessingObject));

    for (const auto& c : kClasses) {
        RegKey k;
        const std::wstring clsidKey = std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + c.clsidStr;
        if (k.create(HKEY_LOCAL_MACHINE, clsidKey) != ERROR_SUCCESS) return SELFREG_E_CLASS;
        k.setString(nullptr, c.name);
        RegKey srv;
        if (srv.create(HKEY_LOCAL_MACHINE, clsidKey + L"\\InprocServer32") != ERROR_SUCCESS) return SELFREG_E_CLASS;
        srv.setString(nullptr, path);
        srv.setString(L"ThreadingModel", L"Both");

        // Audio engine's APO registry (what RegisterAPO() in the WDK writes).
        RegKey a;
        if (a.create(HKEY_LOCAL_MACHINE,
                     std::wstring(L"SOFTWARE\\Classes\\AudioEngine\\AudioProcessingObjects\\") + c.clsidStr) !=
            ERROR_SUCCESS)
            return SELFREG_E_CLASS;
        a.setString(L"FriendlyName", c.name);
        a.setString(L"Copyright", L"Audio_EQ contributors");
        a.setDword(L"MajorVersion", 0);
        a.setDword(L"MinorVersion", 2);
        a.setDword(L"Flags", APO_FLAG_DEFAULT);
        a.setDword(L"MinInputConnections", 1);
        a.setDword(L"MaxInputConnections", 1);
        a.setDword(L"MinOutputConnections", 1);
        a.setDword(L"MaxOutputConnections", 1);
        a.setDword(L"MaxInstances", 0xffffffff);
        a.setDword(L"NumAPOInterfaces", 1);
        a.setString(L"APOInterface0", apoIid);
    }
    return S_OK;
}

STDAPI DllUnregisterServer() {
    for (const auto& c : kClasses) {
        RegDeleteTreeW(HKEY_LOCAL_MACHINE, (std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + c.clsidStr).c_str());
        RegDeleteTreeW(HKEY_LOCAL_MACHINE,
                       (std::wstring(L"SOFTWARE\\Classes\\AudioEngine\\AudioProcessingObjects\\") + c.clsidStr).c_str());
    }
    return S_OK;
}
