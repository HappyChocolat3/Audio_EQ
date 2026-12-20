// Functional test of AudioEQApo.dll without installing it: we play the role
// of the Windows audio engine (load DLL, create the COM object, negotiate a
// float format, lock, process buffers) and check the profile file is applied
// and live-reloaded.
//
//   apo_test.exe <path-to-AudioEQApo.dll>
// Uses %ProgramData% to find profiles, so the test points it at a temp dir.
#include <windows.h>
#include <audioenginebaseapo.h>
#include <audiomediatype.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "aeq_win.h"
#include "reg.h"

using namespace aeqwin;

static int g_fail = 0;
#define CHECK(c)                                                         \
    do {                                                                 \
        if (!(c)) { ++g_fail; std::printf("FAIL line %d: %s\n", __LINE__, #c); } \
        else std::printf("ok   %s\n", #c);                               \
    } while (0)

constexpr GUID kFloat = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};

class FakeType final : public IAudioMediaType {
public:
    FakeType(UINT32 ch, float rate, bool isFloat) {
        f_.guidFormatType = isFloat ? kFloat : GUID{0x00000001, 0x0000, 0x0010, {0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71}};
        f_.dwSamplesPerFrame = ch;
        f_.dwBytesPerSampleContainer = isFloat ? 4 : 2;
        f_.dwValidBitsPerSample = isFloat ? 32 : 16;
        f_.fFramesPerSecond = rate;
        f_.dwChannelMask = ch == 2 ? 3 : 0;
        wf_.wFormatTag = isFloat ? 3 : 1;
        wf_.nChannels = static_cast<WORD>(ch);
        wf_.nSamplesPerSec = static_cast<DWORD>(rate);
        wf_.wBitsPerSample = isFloat ? 32 : 16;
        wf_.nBlockAlign = static_cast<WORD>(ch * wf_.wBitsPerSample / 8);
        wf_.nAvgBytesPerSec = wf_.nSamplesPerSec * wf_.nBlockAlign;
    }
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IAudioMediaType)) {
            *ppv = this;
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
    STDMETHODIMP_(ULONG) Release() override {
        ULONG r = --refs_;
        if (!r) delete this;
        return r;
    }
    STDMETHODIMP IsCompressedFormat(BOOL* p) override { *p = FALSE; return S_OK; }
    STDMETHODIMP IsEqual(IAudioMediaType*, DWORD* p) override { *p = 0; return S_OK; }
    STDMETHODIMP_(const WAVEFORMATEX*) GetAudioFormat() override { return &wf_; }
    STDMETHODIMP GetUncompressedAudioFormat(UNCOMPRESSEDAUDIOFORMAT* p) override { *p = f_; return S_OK; }

private:
    ULONG refs_ = 1;
    UNCOMPRESSEDAUDIOFORMAT f_{};
    WAVEFORMATEX wf_{};
};

static double runSine(IAudioProcessingObjectRT* rt, UINT32 ch, float rate, int blocks) {
    const UINT32 frames = static_cast<UINT32>(rate / 100);  // 10 ms
    std::vector<float> buf(frames * ch);
    APO_CONNECTION_PROPERTY prop{};
    prop.pBuffer = reinterpret_cast<UINT_PTR>(buf.data());
    prop.u32ValidFrameCount = frames;
    prop.u32BufferFlags = BUFFER_VALID;
#ifdef APO_CONNECTION_PROPERTY_SIGNATURE
    prop.u32Signature = APO_CONNECTION_PROPERTY_SIGNATURE;
#endif
    APO_CONNECTION_PROPERTY* in[1] = {&prop};
    APO_CONNECTION_PROPERTY* out[1] = {&prop};
    double acc = 0;
    long n = 0, t = 0;
    for (int b = 0; b < blocks; ++b) {
        for (UINT32 i = 0; i < frames; ++i, ++t) {
            const float s = 0.1f * static_cast<float>(std::sin(2 * 3.14159265358979 * 1000.0 * t / rate));
            for (UINT32 c = 0; c < ch; ++c) buf[i * ch + c] = s;
        }
        prop.u32ValidFrameCount = frames;
        prop.u32BufferFlags = BUFFER_VALID;
        rt->APOProcess(1, in, 1, out);
        if (b >= blocks / 2)
            for (UINT32 i = 0; i < frames; ++i, ++n) acc += double(buf[i * ch]) * buf[i * ch];
    }
    return 20.0 * std::log10(std::sqrt(acc / n) / (0.1 / std::sqrt(2.0)));
}

static void writeProfile(const std::wstring& path, const char* text) {
    // Bump mtime clearly past the previous write (FAT/NTFS granularity).
    Sleep(50);
    writeFileUtf8(path, text);
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) {
        std::printf("usage: apo_test <AudioEQApo.dll>\n");
        return 2;
    }

    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    const std::wstring fakeProgramData = std::wstring(tmp) + L"aeq_apo_test";
    CreateDirectoryW(fakeProgramData.c_str(), nullptr);
    SetEnvironmentVariableW(L"ProgramData", fakeProgramData.c_str());
    CreateDirectoryW(dataDir().c_str(), nullptr);
    writeProfile(defaultProfilePath(), "Name: test\nPreamp: -6 dB\nLimiter: off\n");

    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    HMODULE dll = LoadLibraryW(argv[1]);
    CHECK(dll != nullptr);
    if (!dll) return 1;
    using GetClassObjectFn = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, void**);
    auto getClass = reinterpret_cast<GetClassObjectFn>(GetProcAddress(dll, "DllGetClassObject"));
    CHECK(getClass != nullptr);

    IClassFactory* factory = nullptr;
    CHECK(SUCCEEDED(getClass(CLSID_AeqMFX, __uuidof(IClassFactory), reinterpret_cast<void**>(&factory))));
    IAudioProcessingObject* apo = nullptr;
    CHECK(SUCCEEDED(factory->CreateInstance(nullptr, __uuidof(IAudioProcessingObject), reinterpret_cast<void**>(&apo))));
    factory->Release();
    if (!apo) return 1;

    IAudioProcessingObjectRT* rt = nullptr;
    IAudioProcessingObjectConfiguration* cfg = nullptr;
    IAudioSystemEffects* sfx = nullptr;
    CHECK(SUCCEEDED(apo->QueryInterface(__uuidof(IAudioProcessingObjectRT), reinterpret_cast<void**>(&rt))));
    CHECK(SUCCEEDED(apo->QueryInterface(__uuidof(IAudioProcessingObjectConfiguration), reinterpret_cast<void**>(&cfg))));
    CHECK(SUCCEEDED(apo->QueryInterface(__uuidof(IAudioSystemEffects), reinterpret_cast<void**>(&sfx))));
    if (sfx) sfx->Release();

    APO_REG_PROPERTIES* props = nullptr;
    CHECK(SUCCEEDED(apo->GetRegistrationProperties(&props)));
    if (props) {
        CHECK(IsEqualCLSID(props->clsid, CLSID_AeqMFX));
        CHECK(props->u32NumAPOInterfaces == 1);
        CoTaskMemFree(props);
    }

    // No init data: behaves like an endpoint we know nothing about -> active, uses default.txt.
    CHECK(SUCCEEDED(apo->Initialize(0, nullptr)));
    CHECK(FAILED(apo->Initialize(0, nullptr)));  // second init must be refused

    const UINT32 ch = 2;
    const float rate = 48000.0f;
    auto* fmt = new FakeType(ch, rate, true);
    auto* pcm = new FakeType(ch, rate, false);
    IAudioMediaType* supported = nullptr;
    CHECK(apo->IsInputFormatSupported(nullptr, fmt, &supported) == S_OK);
    if (supported) supported->Release();
    supported = nullptr;
    CHECK(FAILED(apo->IsInputFormatSupported(nullptr, pcm, &supported)));
    pcm->Release();

    APO_CONNECTION_DESCRIPTOR desc{};
    desc.Type = APO_CONNECTION_BUFFER_TYPE_EXTERNAL;
    desc.u32MaxFrameCount = 480;
    desc.pFormat = fmt;
#ifdef APO_CONNECTION_DESCRIPTOR_SIGNATURE
    desc.u32Signature = APO_CONNECTION_DESCRIPTOR_SIGNATURE;
#endif
    APO_CONNECTION_DESCRIPTOR* in[1] = {&desc};
    APO_CONNECTION_DESCRIPTOR* out[1] = {&desc};
    CHECK(SUCCEEDED(cfg->LockForProcess(1, in, 1, out)));

    const double g1 = runSine(rt, ch, rate, 100);
    std::printf("     gain with Preamp -6 dB: %.2f dB\n", g1);
    CHECK(std::fabs(g1 + 6.0) < 0.1);

    // Live reload: change the file while "playing".
    writeProfile(defaultProfilePath(), "Name: test\nPreamp: -12 dB\nLimiter: off\n");
    double g2 = 0;
    for (int i = 0; i < 80; ++i) {  // up to 8 s (watcher also polls every 5 s)
        g2 = runSine(rt, ch, rate, 10);
        if (std::fabs(g2 + 12.0) < 0.2) break;
        Sleep(100);
    }
    std::printf("     gain after reload: %.2f dB\n", g2);
    CHECK(std::fabs(g2 + 12.0) < 0.2);

    writeProfile(defaultProfilePath(), "Bypass: on\nPreamp: -12 dB\n");
    double g3 = 0;
    for (int i = 0; i < 80; ++i) {
        g3 = runSine(rt, ch, rate, 10);
        if (std::fabs(g3) < 0.05) break;
        Sleep(100);
    }
    CHECK(std::fabs(g3) < 0.05);

    HNSTIME latency = -1;
    CHECK(SUCCEEDED(apo->GetLatency(&latency)) && latency >= 0);
    CHECK(SUCCEEDED(cfg->UnlockForProcess()));

    // Mono (Bluetooth hands-free) works too.
    auto* mono = new FakeType(1, 16000.0f, true);
    desc.pFormat = mono;
    desc.u32MaxFrameCount = 160;
    writeProfile(defaultProfilePath(), "Preamp: -3 dB\nLimiter: off\n");
    Sleep(200);
    CHECK(SUCCEEDED(cfg->LockForProcess(1, in, 1, out)));
    double gm = 0;
    for (int i = 0; i < 80; ++i) {
        gm = runSine(rt, 1, 16000.0f, 10);
        if (std::fabs(gm + 3.0) < 0.2) break;
        Sleep(100);
    }
    CHECK(std::fabs(gm + 3.0) < 0.2);
    CHECK(SUCCEEDED(cfg->UnlockForProcess()));
    mono->Release();

    rt->Release();
    cfg->Release();
    apo->Release();
    fmt->Release();

    using CanUnloadFn = HRESULT(STDAPICALLTYPE*)();
    auto canUnload = reinterpret_cast<CanUnloadFn>(GetProcAddress(dll, "DllCanUnloadNow"));
    CHECK(canUnload && canUnload() == S_OK);

    std::printf(g_fail ? "%d FAILED\n" : "all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
