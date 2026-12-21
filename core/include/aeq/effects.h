// Individual effects. All are real-time safe after prepare():
// no allocation, no locks, no exceptions in process().
#pragma once

#include <cstddef>
#include <vector>

#include "aeq/biquad.h"

namespace aeq {

// Look-ahead peak limiter, linked across channels.
class Limiter {
public:
    void prepare(double sampleRate, int channels);
    void setCeilingDb(double db);
    void reset();
    // Interleaved in-place. Adds `latencyFrames()` of delay.
    void process(float* interleaved, std::size_t frames);
    int latencyFrames() const { return lookahead_; }
    double currentGainReductionDb() const;

private:
    int channels_ = 2;
    int lookahead_ = 0;
    double ceiling_ = 0.891;  // -1 dBFS
    double release_ = 0.0;
    double attackStep_ = 0.0;
    double gain_ = 1.0;
    std::vector<float> delay_;       // lookahead_ * channels_
    std::vector<double> peakWindow_; // lookahead_ per-frame peaks (ring)
    int pos_ = 0;
};

// Loudness equalization: slow RMS-following AGC so quiet and loud content
// end up at a similar level. Gain is clamped to [-maxCut, +maxGain].
class LoudnessEq {
public:
    void prepare(double sampleRate, int channels);
    void setTarget(double targetDb, double maxGainDb);
    void reset();
    void process(float* interleaved, std::size_t frames);
    double currentGainDb() const;

private:
    int channels_ = 2;
    double target_ = 0.126;
    double maxGain_ = 4.0;
    double minGain_ = 0.25;
    double rmsCoef_ = 0.0;
    double gainUpCoef_ = 0.0;
    double gainDownCoef_ = 0.0;
    double ms_ = 0.0;   // running mean-square
    double gain_ = 1.0;
    double gate_ = 1e-6; // below this (≈ -60 dBFS) don't raise gain: silence stays silence
};

// Bauer-style crossfeed for headphones: each ear gets a low-passed,
// slightly delayed, attenuated copy of the other channel.
class Crossfeed {
public:
    void prepare(double sampleRate);
    void setAmount(double amount);  // 0..1
    void reset();
    void processStereo(float* interleaved, std::size_t frames);

private:
    double fs_ = 48000;
    double amount_ = 0.0;
    double feedGain_ = 0.0;
    double directGain_ = 1.0;
    Biquad lpL_, lpR_;
    std::vector<float> dl_, dr_;
    int delay_ = 0;
    int pos_ = 0;
};

// "Smart Bass": bass boost that doesn't drown out the rest of the mix.
//  * Linkwitz-Riley crossover: only the band below `freq` is touched, mids
//    and highs pass through unchanged (sum of the bands is flat).
//  * Dynamic: quiet bass gets the full boost, bass that is already loud gets
//    less (never less than the original) — so no global preamp cut and no
//    limiter pumping that would duck vocals on every kick drum.
//  * Psychoacoustic bass: adds 2nd/3rd harmonics of the low band so small
//    speakers without a subwoofer are *heard* producing bass they can't
//    physically reproduce.
class SmartBass {
public:
    void prepare(double sampleRate, int channels);
    void set(double boostDb, double freq, double harmonics);
    void reset();
    void process(float* interleaved, std::size_t frames);
    bool active() const { return boost_ > 1.0001 || harmonics_ > 0.0; }
    double currentBoostDb() const;

    // Small-signal magnitude response (full boost), for drawing the curve.
    static double responseDb(double boostDb, double freq, double f, double sampleRate);

private:
    static constexpr int kMaxCh = 8;
    struct Chan {
        Biquad lp1, lp2, hp1, hp2;   // LR4 crossover
        Biquad hHp, hLp;             // harmonics band-limit
        double env = 0.0;            // per-channel low-band envelope (for harmonics)
    };
    double fs_ = 48000;
    int channels_ = 2;
    double freq_ = 100;
    double boost_ = 1.0;
    double harmonics_ = 0.0;
    double threshold_ = 0.35;        // low-band peak (≈ -9 dBFS) where boost starts backing off
    double envAtt_ = 0, envRel_ = 0, gainAtt_ = 0, gainRel_ = 0, hEnvRel_ = 0;
    double linkedEnv_ = 0.0;
    double gain_ = 1.0;
    Chan ch_[kMaxCh];
};

// Mid/side stereo width.
void applyStereoWidth(float* interleaved, std::size_t frames, int channels, double width);

// Freeverb-style reverb (Jezar's public-domain algorithm), stereo.
class Reverb {
public:
    void prepare(double sampleRate);
    void set(double roomSize, double damping, double wet, double width);
    void reset();
    void processStereo(float* interleaved, std::size_t frames);

private:
    struct Comb {
        std::vector<float> buf;
        int idx = 0;
        float store = 0;
        float process(float in, float feedback, float damp1, float damp2) {
            float out = buf[idx];
            store = out * damp2 + store * damp1;
            buf[idx] = in + store * feedback;
            if (++idx >= static_cast<int>(buf.size())) idx = 0;
            return out;
        }
    };
    struct AllPassD {
        std::vector<float> buf;
        int idx = 0;
        float process(float in) {
            float b = buf[idx];
            float out = -in + b;
            buf[idx] = in + b * 0.5f;
            if (++idx >= static_cast<int>(buf.size())) idx = 0;
            return out;
        }
    };
    static constexpr int kCombs = 8;
    static constexpr int kAllPasses = 4;
    Comb combL_[kCombs], combR_[kCombs];
    AllPassD apL_[kAllPasses], apR_[kAllPasses];
    float feedback_ = 0.84f, damp1_ = 0.2f, damp2_ = 0.8f;
    float wet1_ = 0, wet2_ = 0, dry_ = 1;
    bool active_ = false;
};

}  // namespace aeq
