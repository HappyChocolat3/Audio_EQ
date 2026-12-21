// The complete processing chain for one output stream.
//
//   preamp -> graphic EQ -> parametric EQ -> bass boost -> clarity -> smart bass
//          -> stereo width -> crossfeed -> environment reverb
//          -> loudness EQ -> output gain -> limiter
//
// Works for any channel count: 1 (mono BT headsets in hands-free mode —
// something FxSound refuses), 2, 5.1, 7.1. Stereo-only effects use the
// front-left/front-right pair.
#pragma once

#include <atomic>
#include <cstddef>
#include <mutex>
#include <vector>

#include "aeq/biquad.h"
#include "aeq/effects.h"
#include "aeq/profile.h"

namespace aeq {

class Processor {
public:
    // Allocate everything. Not real-time safe. Call again when the stream
    // format changes (sample rate / channels — e.g. BT switching A2DP<->HFP).
    void prepare(double sampleRate, int channels, std::size_t maxFrames = 4096);

    // Thread-safe, may be called from the UI/IPC thread at any time.
    // The audio thread picks the change up at the start of its next block.
    void setProfile(const Profile& p);

    // Real-time: no allocation, never blocks (uses try_lock).
    void process(float* interleaved, std::size_t frames);

    void setBypass(bool b) { bypass_.store(b, std::memory_order_relaxed); }
    bool bypass() const { return bypass_.load(std::memory_order_relaxed); }

    int latencyFrames() const { return limiter_.latencyFrames(); }
    double sampleRate() const { return fs_; }
    int channels() const { return channels_; }

    // Meters for the UI (approximate, read from any thread).
    double limiterReductionDb() const { return meterLimiterDb_.load(std::memory_order_relaxed); }
    double loudnessGainDb() const { return meterLoudnessDb_.load(std::memory_order_relaxed); }
    double smartBassBoostDb() const { return meterSmartBassDb_.load(std::memory_order_relaxed); }

private:
    void applyPending();       // audio thread
    void rebuildFilters();     // audio thread, no allocation (fixed capacity)

    static constexpr int kMaxFilters = 10 + 32 + 2;  // graphic + parametric + bass/clarity
    static constexpr int kMaxChannels = 8;

    double fs_ = 48000.0;
    int channels_ = 2;
    std::size_t maxFrames_ = 4096;

    Profile active_;
    Profile pending_;
    std::mutex pendingMutex_;
    std::atomic<bool> dirty_{false};
    std::atomic<bool> bypass_{false};

    BiquadCoeffs coeffs_[kMaxFilters];
    int numFilters_ = 0;
    Biquad filters_[kMaxChannels][kMaxFilters];

    float preamp_ = 1.0f;
    float output_ = 1.0f;

    SmartBass smartBass_;
    Crossfeed crossfeed_;
    Reverb reverb_;
    LoudnessEq loudness_;
    Limiter limiter_;
    std::vector<float> stereoScratch_;

    std::atomic<double> meterLimiterDb_{0.0};
    std::atomic<double> meterLoudnessDb_{0.0};
    std::atomic<double> meterSmartBassDb_{0.0};
};

// Magnitude response (dB) of the EQ part of a profile (preamp, graphic,
// parametric, bass, clarity) — for drawing the curve in the UI.
std::vector<double> profileResponseDb(const Profile& p, double sampleRate,
                                      const std::vector<double>& freqs);

// Collect all EQ filters of a profile (graphic + parametric + bass + clarity).
std::vector<FilterParams> profileFilters(const Profile& p);

// Preamp that keeps the EQ curve's highest point at 0 dB (headroom).
double suggestedPreampDb(const Profile& p, double sampleRate = 48000.0);

}  // namespace aeq
