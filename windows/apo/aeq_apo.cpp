#include "aeq_apo.h"

#include <propsys.h>

#include <algorithm>
#include <cstring>
#include <vector>

#include "reg.h"

// Older SDKs don't always define these.
#ifndef APOERR_ALREADY_INITIALIZED
#define APOERR_ALREADY_INITIALIZED _HRESULT_TYPEDEF_(0x887D0001)
#endif
#ifndef APOERR_NOT_INITIALIZED
#define APOERR_NOT_INITIALIZED _HRESULT_TYPEDEF_(0x887D0002)
#endif
#ifndef APOERR_FORMAT_NOT_SUPPORTED
#define APOERR_FORMAT_NOT_SUPPORTED _HRESULT_TYPEDEF_(0x887D0003)
#endif
#ifndef APOERR_INVALID_CONNECTION_FORMAT
#define APOERR_INVALID_CONNECTION_FORMAT _HRESULT_TYPEDEF_(0x887D0005)
#endif
#ifndef APOERR_ALREADY_LOCKED
#define APOERR_ALREADY_LOCKED _HRESULT_TYPEDEF_(0x887D000A)
#endif
#ifndef APOERR_NOT_LOCKED
#define APOERR_NOT_LOCKED _HRESULT_TYPEDEF_(0x887D000B)
#endif

extern std::atomic<long> g_objects;  // dllmain.cpp

namespace aeqwin {

namespace {

// KSDATAFORMAT_SUBTYPE_IEEE_FLOAT
constexpr GUID kFloatSubtype = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
// PKEY_AudioEndpoint_GUID
constexpr PROPERTYKEY kPkeyEndpointGuid = {
    {0x1da5d803, 0xd492, 0x4edd, {0x8c, 0x23, 0xe0, 0xc0, 0xff, 0xee, 0x7f, 0x0e}}, 4};

bool isOurClsid(const CLSID& c) {
    return IsEqualCLSID(c, CLSID_AeqSFX) || IsEqualCLSID(c, CLSID_AeqMFX) || IsEqualCLSID(c, CLSID_AeqEFX);
}

const CLSID& slotClsid(Slot s) {
    switch (s) {
        case Slot::SFX: return CLSID_AeqSFX;
        case Slot::MFX: return CLSID_AeqMFX;
        case Slot::EFX: return CLSID_AeqEFX;
    }
    return CLSID_AeqMFX;
}

template <class T>
void safeRelease(T*& p) {
    if (p) p->Release();
    p = nullptr;
}

}  // namespace

AeqApo::AeqApo(Slot slot) : slot_(slot) { ++g_objects; }

AeqApo::~AeqApo() {
    stopWatcher();
    if (childLocked_ && childCfg_) childCfg_->UnlockForProcess();
    safeRelease(childCfg_);
    safeRelease(childRT_);
    safeRelease(child_);
    --g_objects;
}

STDMETHODIMP AeqApo::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IAudioProcessingObject))
        *ppv = static_cast<IAudioProcessingObject*>(this);
    else if (riid == __uuidof(IAudioProcessingObjectRT))
        *ppv = static_cast<IAudioProcessingObjectRT*>(this);
    else if (riid == __uuidof(IAudioProcessingObjectConfiguration))
        *ppv = static_cast<IAudioProcessingObjectConfiguration*>(this);
    else if (riid == __uuidof(IAudioSystemEffects))
        *ppv = static_cast<IAudioSystemEffects*>(this);
    else
        return E_NOINTERFACE;
    AddRef();
    return S_OK;
}

STDMETHODIMP_(ULONG) AeqApo::AddRef() { return ++refs_; }

STDMETHODIMP_(ULONG) AeqApo::Release() {
    const ULONG r = --refs_;
    if (r == 0) delete this;
    return r;
}

// ------------------------------------------------- IAudioProcessingObject

STDMETHODIMP AeqApo::Reset() {
    if (child_) child_->Reset();
    if (locked_) proc_.prepare(sampleRate_, static_cast<int>(channels_), 4096);
    return S_OK;
}

STDMETHODIMP AeqApo::GetLatency(HNSTIME* pTime) {
    if (!pTime) return E_POINTER;
    HNSTIME childLatency = 0;
    if (child_) child_->GetLatency(&childLatency);
    const double ours = active_ && sampleRate_ > 0 ? proc_.latencyFrames() / double(sampleRate_) : 0.0;
    *pTime = childLatency + static_cast<HNSTIME>(ours * 1e7);
    return S_OK;
}

STDMETHODIMP AeqApo::GetRegistrationProperties(APO_REG_PROPERTIES** ppRegProps) {
    if (!ppRegProps) return E_POINTER;
    auto* p = static_cast<APO_REG_PROPERTIES*>(CoTaskMemAlloc(sizeof(APO_REG_PROPERTIES)));
    if (!p) return E_OUTOFMEMORY;
    ZeroMemory(p, sizeof *p);
    p->clsid = slotClsid(slot_);
    p->Flags = APO_FLAG_DEFAULT;
    wcscpy_s(p->szFriendlyName, L"Audio_EQ");
    wcscpy_s(p->szCopyrightInfo, L"Audio_EQ contributors");
    p->u32MajorVersion = 0;
    p->u32MinorVersion = 2;
    p->u32MinInputConnections = 1;
    p->u32MaxInputConnections = 1;
    p->u32MinOutputConnections = 1;
    p->u32MaxOutputConnections = 1;
    p->u32MaxInstances = 0xffffffff;
    p->u32NumAPOInterfaces = 1;
    p->iidAPOInterfaceList[0] = __uuidof(IAudioProcessingObject);
    *ppRegProps = p;
    return S_OK;
}

STDMETHODIMP AeqApo::Initialize(UINT32 cbDataSize, BYTE* pbyData) {
    if (initialized_) return APOERR_ALREADY_INITIALIZED;

    IPropertyStore* endpointProps = nullptr;
    bool discoveryOnly = false;
    if (pbyData && cbDataSize >= sizeof(APOInitBaseStruct)) {
        const auto* base = reinterpret_cast<const APOInitBaseStruct*>(pbyData);
        if (base->cbSize == sizeof(APOInitSystemEffects2) && cbDataSize >= sizeof(APOInitSystemEffects2)) {
            const auto* init = reinterpret_cast<const APOInitSystemEffects2*>(pbyData);
            endpointProps = init->pAPOEndpointProperties;
            discoveryOnly = init->InitializeForDiscoveryOnly != FALSE;
        } else if (base->cbSize == sizeof(APOInitSystemEffects) && cbDataSize >= sizeof(APOInitSystemEffects)) {
            endpointProps = reinterpret_cast<const APOInitSystemEffects*>(pbyData)->pAPOEndpointProperties;
        }
    }

    if (endpointProps) {
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(endpointProps->GetValue(kPkeyEndpointGuid, &v)) && v.vt == VT_LPWSTR && v.pwszVal)
            endpointGuid_ = toLower(v.pwszVal);
        PropVariantClear(&v);
    }

    // Which of our instances on this endpoint does the processing?
    active_ = true;
    if (!endpointGuid_.empty()) {
        RegKey k;
        if (k.open(HKEY_LOCAL_MACHINE, std::wstring(kOurEndpointsKey) + L"\\" + endpointGuid_) == ERROR_SUCCESS) {
            DWORD s = 0;
            if (k.getDword(L"ProcessSlot", s)) active_ = (s == static_cast<DWORD>(slot_));
        }
    }

    createChild(cbDataSize, pbyData);

    if (!discoveryOnly && active_) {
        loadProfile();
        startWatcher();
    }
    initialized_ = true;
    return S_OK;
}

void AeqApo::createChild(UINT32 cbDataSize, BYTE* pbyData) {
    if (endpointGuid_.empty()) return;
    RegKey k;
    if (k.open(HKEY_LOCAL_MACHINE, std::wstring(kOurEndpointsKey) + L"\\" + endpointGuid_) != ERROR_SUCCESS) return;
    std::wstring clsidStr;
    if (!k.getString((std::wstring(L"Child_") + slotName(slot_)).c_str(), clsidStr)) return;
    CLSID clsid;
    if (FAILED(CLSIDFromString(clsidStr.c_str(), &clsid)) || isOurClsid(clsid)) return;

    if (FAILED(CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IAudioProcessingObject),
                                reinterpret_cast<void**>(&child_))))
        return;

    // Same init data, but with the child's own CLSID.
    std::vector<BYTE> data(pbyData, pbyData + cbDataSize);
    if (data.size() >= sizeof(APOInitBaseStruct))
        reinterpret_cast<APOInitBaseStruct*>(data.data())->clsid = clsid;

    if (FAILED(child_->Initialize(cbDataSize, data.empty() ? nullptr : data.data())) ||
        FAILED(child_->QueryInterface(__uuidof(IAudioProcessingObjectRT), reinterpret_cast<void**>(&childRT_))) ||
        FAILED(child_->QueryInterface(__uuidof(IAudioProcessingObjectConfiguration),
                                      reinterpret_cast<void**>(&childCfg_)))) {
        // Vendor APO misbehaves: run without it rather than break audio.
        safeRelease(childCfg_);
        safeRelease(childRT_);
        safeRelease(child_);
    }
}

HRESULT AeqApo::checkFormat(IAudioMediaType* requested, IAudioMediaType** supported) {
    if (!requested || !supported) return E_POINTER;
    *supported = nullptr;
    UNCOMPRESSEDAUDIOFORMAT f{};
    if (FAILED(requested->GetUncompressedAudioFormat(&f))) return APOERR_FORMAT_NOT_SUPPORTED;
    if (!IsEqualGUID(f.guidFormatType, kFloatSubtype) || f.dwBytesPerSampleContainer != 4 ||
        f.dwSamplesPerFrame == 0 || f.dwSamplesPerFrame > 8)
        return APOERR_FORMAT_NOT_SUPPORTED;
    requested->AddRef();
    *supported = requested;
    return S_OK;
}

STDMETHODIMP AeqApo::IsInputFormatSupported(IAudioMediaType* pOpposite, IAudioMediaType* pRequested,
                                            IAudioMediaType** ppSupported) {
    if (child_) {
        HRESULT hr = child_->IsInputFormatSupported(pOpposite, pRequested, ppSupported);
        if (FAILED(hr) || !ppSupported || !*ppSupported) return hr;
        IAudioMediaType* tmp = nullptr;
        if (FAILED(checkFormat(*ppSupported, &tmp))) {
            safeRelease(*ppSupported);
            return APOERR_FORMAT_NOT_SUPPORTED;
        }
        tmp->Release();
        return hr;
    }
    return checkFormat(pRequested, ppSupported);
}

STDMETHODIMP AeqApo::IsOutputFormatSupported(IAudioMediaType* pOpposite, IAudioMediaType* pRequested,
                                             IAudioMediaType** ppSupported) {
    if (child_) {
        HRESULT hr = child_->IsOutputFormatSupported(pOpposite, pRequested, ppSupported);
        if (FAILED(hr) || !ppSupported || !*ppSupported) return hr;
        IAudioMediaType* tmp = nullptr;
        if (FAILED(checkFormat(*ppSupported, &tmp))) {
            safeRelease(*ppSupported);
            return APOERR_FORMAT_NOT_SUPPORTED;
        }
        tmp->Release();
        return hr;
    }
    return checkFormat(pRequested, ppSupported);
}

STDMETHODIMP AeqApo::GetInputChannelCount(UINT32* pu32ChannelCount) {
    if (!pu32ChannelCount) return E_POINTER;
    *pu32ChannelCount = channels_;
    return S_OK;
}

// ------------------------------------ IAudioProcessingObjectConfiguration

STDMETHODIMP AeqApo::LockForProcess(UINT32 nIn, APO_CONNECTION_DESCRIPTOR** ppIn, UINT32 nOut,
                                    APO_CONNECTION_DESCRIPTOR** ppOut) {
    if (!initialized_) return APOERR_NOT_INITIALIZED;
    if (locked_) return APOERR_ALREADY_LOCKED;
    if (nIn != 1 || nOut != 1 || !ppIn || !ppOut || !ppIn[0] || !ppOut[0]) return E_INVALIDARG;

    UNCOMPRESSEDAUDIOFORMAT inF{}, outF{};
    if (!ppIn[0]->pFormat || !ppOut[0]->pFormat || FAILED(ppIn[0]->pFormat->GetUncompressedAudioFormat(&inF)) ||
        FAILED(ppOut[0]->pFormat->GetUncompressedAudioFormat(&outF)))
        return APOERR_INVALID_CONNECTION_FORMAT;
    if (!IsEqualGUID(inF.guidFormatType, kFloatSubtype) || inF.dwSamplesPerFrame != outF.dwSamplesPerFrame ||
        inF.fFramesPerSecond != outF.fFramesPerSecond)
        return APOERR_INVALID_CONNECTION_FORMAT;

    if (childCfg_) {
        if (SUCCEEDED(childCfg_->LockForProcess(nIn, ppIn, nOut, ppOut))) {
            childLocked_ = true;
        } else {
            safeRelease(childCfg_);
            safeRelease(childRT_);
            safeRelease(child_);
        }
    }

    channels_ = inF.dwSamplesPerFrame;
    sampleRate_ = inF.fFramesPerSecond;
    // Format may change (e.g. BT A2DP stereo 48k -> HFP mono 16k): prepare()
    // reallocates for the new format. Not real-time, LockForProcess isn't either.
    proc_.prepare(sampleRate_, static_cast<int>(channels_), std::max<UINT32>(ppIn[0]->u32MaxFrameCount, 64));
    locked_ = true;
    return S_OK;
}

STDMETHODIMP AeqApo::UnlockForProcess() {
    if (!locked_) return APOERR_NOT_LOCKED;
    if (childLocked_ && childCfg_) childCfg_->UnlockForProcess();
    childLocked_ = false;
    locked_ = false;
    return S_OK;
}

// ------------------------------------------------ IAudioProcessingObjectRT

STDMETHODIMP_(void) AeqApo::APOProcess(UINT32 nIn, APO_CONNECTION_PROPERTY** ppIn, UINT32 nOut,
                                       APO_CONNECTION_PROPERTY** ppOut) {
    if (nIn < 1 || nOut < 1) return;
    APO_CONNECTION_PROPERTY* in = ppIn[0];
    APO_CONNECTION_PROPERTY* out = ppOut[0];
    const UINT32 frames = in->u32ValidFrameCount;
    const std::size_t samples = static_cast<std::size_t>(frames) * channels_;
    auto* outBuf = reinterpret_cast<float*>(out->pBuffer);

    if (childRT_ && childLocked_) {
        childRT_->APOProcess(nIn, ppIn, nOut, ppOut);
    } else {
        if (in->u32BufferFlags == BUFFER_SILENT) {
            std::memset(outBuf, 0, samples * sizeof(float));
        } else if (in->pBuffer != out->pBuffer) {
            std::memcpy(outBuf, reinterpret_cast<const float*>(in->pBuffer), samples * sizeof(float));
        }
        out->u32ValidFrameCount = frames;
        out->u32BufferFlags = in->u32BufferFlags;
    }

    if (!active_) return;

    if (out->u32BufferFlags == BUFFER_SILENT) {
        // Keep processing silence so reverb/limiter tails decay naturally.
        std::memset(outBuf, 0, static_cast<std::size_t>(out->u32ValidFrameCount) * channels_ * sizeof(float));
    }
    proc_.process(outBuf, out->u32ValidFrameCount);
    out->u32BufferFlags = BUFFER_VALID;
}

STDMETHODIMP_(UINT32) AeqApo::CalcInputFrames(UINT32 n) { return n; }
STDMETHODIMP_(UINT32) AeqApo::CalcOutputFrames(UINT32 n) { return n; }

// ---------------------------------------------------------- profile watch

void AeqApo::loadProfile() {
    std::wstring path;
    if (!endpointGuid_.empty()) {
        const std::wstring p = deviceProfilePath(endpointGuid_);
        if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) path = p;
    }
    if (path.empty()) {
        const std::wstring d = defaultProfilePath();
        if (GetFileAttributesW(d.c_str()) != INVALID_FILE_ATTRIBUTES) path = d;
    }

    if (path.empty()) {
        if (!lastPath_.empty()) proc_.setProfile(aeq::Profile{});  // file deleted -> flat
        lastPath_.clear();
        return;
    }

    std::string text;
    FILETIME ft{};
    if (!readFileUtf8(path, text, &ft)) return;
    if (path == lastPath_ && CompareFileTime(&ft, &lastWrite_) == 0) return;

    aeq::Profile p;
    if (aeq::parseProfile(text, p)) {
        proc_.setProfile(p);
        lastPath_ = path;
        lastWrite_ = ft;
    }
}

void AeqApo::startWatcher() {
    stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!stopEvent_) return;
    watcher_ = std::thread([this] {
        HANDLE change = INVALID_HANDLE_VALUE;
        for (;;) {
            if (change == INVALID_HANDLE_VALUE)
                change = FindFirstChangeNotificationW(dataDir().c_str(), TRUE,
                                                      FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_FILE_NAME);
            DWORD r;
            if (change != INVALID_HANDLE_VALUE) {
                HANDLE hs[2] = {stopEvent_, change};
                r = WaitForMultipleObjects(2, hs, FALSE, 5000);
            } else {
                // Data folder doesn't exist (yet): poll.
                r = WaitForSingleObject(stopEvent_, 2000);
                if (r == WAIT_TIMEOUT) r = WAIT_OBJECT_0 + 1;
            }
            if (r == WAIT_OBJECT_0) break;
            if (r == WAIT_OBJECT_0 + 1) {
                Sleep(30);  // let the writer finish
                if (change != INVALID_HANDLE_VALUE && !FindNextChangeNotification(change)) {
                    FindCloseChangeNotification(change);
                    change = INVALID_HANDLE_VALUE;
                }
            }
            loadProfile();  // also on timeout: cheap, catches missed notifications
        }
        if (change != INVALID_HANDLE_VALUE) FindCloseChangeNotification(change);
    });
}

void AeqApo::stopWatcher() {
    if (stopEvent_) {
        SetEvent(stopEvent_);
        if (watcher_.joinable()) watcher_.join();
        CloseHandle(stopEvent_);
        stopEvent_ = nullptr;
    }
}

HRESULT createApo(Slot slot, REFIID riid, void** ppv) {
    auto* apo = new (std::nothrow) AeqApo(slot);
    if (!apo) return E_OUTOFMEMORY;
    const HRESULT hr = apo->QueryInterface(riid, ppv);
    apo->Release();
    return hr;
}

}  // namespace aeqwin
