// Audio_EQ Audio Processing Object.
//
// Loaded by audiodg.exe into the endpoint's effect chain. If the endpoint
// already had a vendor APO in our slot (e.g. Realtek), we create it as a
// child and run it first, so vendor processing (jack/speaker tuning) keeps
// working and our EQ runs on top.
#pragma once

#include <windows.h>
#include <audioenginebaseapo.h>
#include <audiomediatype.h>

#include <atomic>
#include <memory>
#include <string>
#include <thread>

#include "aeq/processor.h"
#include "aeq_win.h"

namespace aeqwin {

class AeqApo final : public IAudioProcessingObject,
                     public IAudioProcessingObjectRT,
                     public IAudioProcessingObjectConfiguration,
                     public IAudioSystemEffects {
public:
    explicit AeqApo(Slot slot);

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    // IAudioProcessingObject
    STDMETHODIMP Reset() override;
    STDMETHODIMP GetLatency(HNSTIME* pTime) override;
    STDMETHODIMP GetRegistrationProperties(APO_REG_PROPERTIES** ppRegProps) override;
    STDMETHODIMP Initialize(UINT32 cbDataSize, BYTE* pbyData) override;
    STDMETHODIMP IsInputFormatSupported(IAudioMediaType* pOppositeFormat, IAudioMediaType* pRequestedInputFormat,
                                        IAudioMediaType** ppSupportedInputFormat) override;
    STDMETHODIMP IsOutputFormatSupported(IAudioMediaType* pOppositeFormat, IAudioMediaType* pRequestedOutputFormat,
                                         IAudioMediaType** ppSupportedOutputFormat) override;
    STDMETHODIMP GetInputChannelCount(UINT32* pu32ChannelCount) override;

    // IAudioProcessingObjectRT
    STDMETHODIMP_(void) APOProcess(UINT32 u32NumInputConnections, APO_CONNECTION_PROPERTY** ppInputConnections,
                                   UINT32 u32NumOutputConnections,
                                   APO_CONNECTION_PROPERTY** ppOutputConnections) override;
    STDMETHODIMP_(UINT32) CalcInputFrames(UINT32 u32OutputFrameCount) override;
    STDMETHODIMP_(UINT32) CalcOutputFrames(UINT32 u32InputFrameCount) override;

    // IAudioProcessingObjectConfiguration
    STDMETHODIMP LockForProcess(UINT32 u32NumInputConnections, APO_CONNECTION_DESCRIPTOR** ppInputConnections,
                                UINT32 u32NumOutputConnections,
                                APO_CONNECTION_DESCRIPTOR** ppOutputConnections) override;
    STDMETHODIMP UnlockForProcess() override;

private:
    ~AeqApo();

    HRESULT checkFormat(IAudioMediaType* requested, IAudioMediaType** supported);
    void createChild(UINT32 cbDataSize, BYTE* pbyData);
    void loadProfile();
    void startWatcher();
    void stopWatcher();

    std::atomic<ULONG> refs_{1};
    const Slot slot_;
    bool initialized_ = false;
    bool locked_ = false;
    bool active_ = false;  // this instance runs the DSP (others only pass through)

    std::wstring endpointGuid_;
    UINT32 channels_ = 2;
    float sampleRate_ = 48000.0f;

    // Wrapped vendor APO (optional).
    IAudioProcessingObject* child_ = nullptr;
    IAudioProcessingObjectRT* childRT_ = nullptr;
    IAudioProcessingObjectConfiguration* childCfg_ = nullptr;
    bool childLocked_ = false;

    aeq::Processor proc_;

    HANDLE stopEvent_ = nullptr;
    std::thread watcher_;
    FILETIME lastWrite_{};
    std::wstring lastPath_;
};

HRESULT createApo(Slot slot, REFIID riid, void** ppv);

}  // namespace aeqwin
