#include "aeq/effects.h"

#include <algorithm>
#include <cmath>

namespace aeq {

namespace {
inline double dbToLin(double db) { return std::pow(10.0, db / 20.0); }
inline double linToDb(double g) { return 20.0 * std::log10(std::max(g, 1e-12)); }
inline double timeCoef(double seconds, double fs) {
    return std::exp(-1.0 / (std::max(seconds, 1e-6) * fs));
}
}  // namespace

// ---------------------------------------------------------------- Limiter

void Limiter::prepare(double fs, int channels) {
    channels_ = std::max(channels, 1);
    lookahead_ = std::max(1, static_cast<int>(fs * 0.0015));  // 1.5 ms
    release_ = timeCoef(0.080, fs);
    attackStep_ = 1.0 / lookahead_;
    delay_.assign(static_cast<std::size_t>(lookahead_) * channels_, 0.0f);
    peakWindow_.assign(lookahead_, 0.0);
    reset();
}

void Limiter::setCeilingDb(double db) { ceiling_ = dbToLin(std::min(db, 0.0)); }

void Limiter::reset() {
    std::fill(delay_.begin(), delay_.end(), 0.0f);
    std::fill(peakWindow_.begin(), peakWindow_.end(), 0.0);
    gain_ = 1.0;
    pos_ = 0;
}

double Limiter::currentGainReductionDb() const { return -linToDb(gain_); }

void Limiter::process(float* x, std::size_t frames) {
    for (std::size_t n = 0; n < frames; ++n) {
        float* frame = x + n * channels_;

        double peak = 0.0;
        for (int c = 0; c < channels_; ++c) peak = std::max(peak, std::fabs(double(frame[c])));
        peakWindow_[pos_] = peak;

        // Max peak over the lookahead window (window is small: 72 frames @48k).
        double windowPeak = 0.0;
        for (double p : peakWindow_) windowPeak = std::max(windowPeak, p);

        const double target = windowPeak > ceiling_ ? ceiling_ / windowPeak : 1.0;
        if (target < gain_) {
            // Linear ramp down so we reach target by the time the peak exits the delay.
            gain_ = std::max(target, gain_ - attackStep_);
            if (gain_ < target) gain_ = target;
        } else {
            gain_ = target + (gain_ - target) * release_;
        }

        float* d = &delay_[static_cast<std::size_t>(pos_) * channels_];
        for (int c = 0; c < channels_; ++c) {
            const float delayed = d[c];
            d[c] = frame[c];
            float y = static_cast<float>(delayed * gain_);
            // Final safety clip (ramp may be slightly late on extreme transients).
            const float ce = static_cast<float>(ceiling_);
            frame[c] = std::clamp(y, -ce, ce);
        }
        if (++pos_ >= lookahead_) pos_ = 0;
    }
}

// ------------------------------------------------------------- LoudnessEq

void LoudnessEq::prepare(double fs, int channels) {
    channels_ = std::max(channels, 1);
    rmsCoef_ = timeCoef(0.400, fs);       // loudness window
    gainUpCoef_ = timeCoef(2.0, fs);      // rise slowly (no pumping)
    gainDownCoef_ = timeCoef(0.150, fs);  // fall fast (no blasting)
    reset();
}

void LoudnessEq::setTarget(double targetDb, double maxGainDb) {
    target_ = dbToLin(targetDb);
    maxGain_ = dbToLin(std::max(maxGainDb, 0.0));
    minGain_ = dbToLin(-std::max(maxGainDb, 0.0));
}

void LoudnessEq::reset() {
    ms_ = 0.0;
    gain_ = 1.0;
}

double LoudnessEq::currentGainDb() const { return linToDb(gain_); }

void LoudnessEq::process(float* x, std::size_t frames) {
    for (std::size_t n = 0; n < frames; ++n) {
        float* frame = x + n * channels_;
        double sq = 0.0;
        for (int c = 0; c < channels_; ++c) sq += double(frame[c]) * frame[c];
        sq /= channels_;
        ms_ = sq + (ms_ - sq) * rmsCoef_;

        const double rms = std::sqrt(ms_);
        double desired;
        if (rms < gate_) {
            desired = std::min(gain_, 1.0);  // silence: never pump noise up
        } else {
            desired = std::clamp(target_ / rms, minGain_, maxGain_);
        }
        const double coef = desired > gain_ ? gainUpCoef_ : gainDownCoef_;
        gain_ = desired + (gain_ - desired) * coef;

        const float g = static_cast<float>(gain_);
        for (int c = 0; c < channels_; ++c) frame[c] *= g;
    }
}

// -------------------------------------------------------------- Crossfeed

void Crossfeed::prepare(double fs) {
    fs_ = fs;
    delay_ = std::max(1, static_cast<int>(fs * 0.0003));  // ~0.3 ms interaural delay
    dl_.assign(delay_, 0.0f);
    dr_.assign(delay_, 0.0f);
    setAmount(amount_);
    reset();
}

void Crossfeed::setAmount(double amount) {
    amount_ = std::clamp(amount, 0.0, 1.0);
    // amount 1 -> feed at about -4.5 dB, amount small -> ~ -15 dB
    feedGain_ = amount_ <= 0.0 ? 0.0 : dbToLin(-15.0 + 10.5 * amount_);
    // Keep perceived loudness roughly constant for centered content.
    directGain_ = 1.0 / (1.0 + feedGain_);
    FilterParams lp{FilterType::LowPass, 700.0, 0.0, 0.5, true};
    const auto c = BiquadCoeffs::design(lp, fs_);
    lpL_.setCoeffs(c);
    lpR_.setCoeffs(c);
}

void Crossfeed::reset() {
    lpL_.reset();
    lpR_.reset();
    std::fill(dl_.begin(), dl_.end(), 0.0f);
    std::fill(dr_.begin(), dr_.end(), 0.0f);
    pos_ = 0;
}

void Crossfeed::processStereo(float* x, std::size_t frames) {
    if (feedGain_ <= 0.0) return;
    const float fg = static_cast<float>(feedGain_);
    const float dg = static_cast<float>(directGain_);
    for (std::size_t n = 0; n < frames; ++n) {
        const float l = x[2 * n];
        const float r = x[2 * n + 1];
        const float fl = dl_[pos_];
        const float fr = dr_[pos_];
        dl_[pos_] = lpL_.process(l);
        dr_[pos_] = lpR_.process(r);
        if (++pos_ >= delay_) pos_ = 0;
        x[2 * n] = dg * (l + fg * fr);
        x[2 * n + 1] = dg * (r + fg * fl);
    }
}

// -------------------------------------------------------------- SmartBass

void SmartBass::prepare(double fs, int channels) {
    fs_ = fs;
    channels_ = std::clamp(channels, 1, kMaxCh);
    envAtt_ = timeCoef(0.002, fs);
    envRel_ = timeCoef(0.150, fs);
    gainAtt_ = timeCoef(0.005, fs);   // back off quickly when bass gets loud
    gainRel_ = timeCoef(0.200, fs);   // come back smoothly
    hEnvRel_ = timeCoef(0.030, fs);
    set(20.0 * std::log10(boost_), freq_, harmonics_);
    reset();
}

void SmartBass::set(double boostDb, double freq, double harmonics) {
    boost_ = dbToLin(std::clamp(boostDb, 0.0, 18.0));
    freq_ = std::clamp(freq, 40.0, 250.0);
    harmonics_ = std::clamp(harmonics, 0.0, 1.0);
    const auto lp = BiquadCoeffs::design({FilterType::LowPass, freq_, 0, 0.7071, true}, fs_);
    const auto hp = BiquadCoeffs::design({FilterType::HighPass, freq_, 0, 0.7071, true}, fs_);
    // Harmonics live between the crossover and ~4x it: above what the
    // speaker can't do, below where they'd sound like distortion.
    const auto hHp = BiquadCoeffs::design({FilterType::HighPass, freq_ * 1.2, 0, 0.7071, true}, fs_);
    const auto hLp = BiquadCoeffs::design({FilterType::LowPass, freq_ * 4.0, 0, 0.7071, true}, fs_);
    for (auto& c : ch_) {
        c.lp1.setCoeffs(lp);
        c.lp2.setCoeffs(lp);
        c.hp1.setCoeffs(hp);
        c.hp2.setCoeffs(hp);
        c.hHp.setCoeffs(hHp);
        c.hLp.setCoeffs(hLp);
    }
}

void SmartBass::reset() {
    for (auto& c : ch_) {
        c.lp1.reset(); c.lp2.reset(); c.hp1.reset(); c.hp2.reset();
        c.hHp.reset(); c.hLp.reset();
        c.env = 0.0;
    }
    linkedEnv_ = 0.0;
    gain_ = boost_;
}

double SmartBass::currentBoostDb() const { return linToDb(gain_); }

double SmartBass::responseDb(double boostDb, double freq, double f, double fs) {
    const auto lp = BiquadCoeffs::design({FilterType::LowPass, freq, 0, 0.7071, true}, fs);
    const auto hp = BiquadCoeffs::design({FilterType::HighPass, freq, 0, 0.7071, true}, fs);
    const std::complex<double> l = lp.response(f, fs), h = hp.response(f, fs);
    const std::complex<double> sum = l * l * dbToLin(boostDb) + h * h;
    return linToDb(std::abs(sum));
}

void SmartBass::process(float* x, std::size_t frames) {
    if (!active()) return;
    const int C = channels_;
    const double hAmt = harmonics_ * 0.8;
    for (std::size_t n = 0; n < frames; ++n) {
        float* f = x + n * C;
        float low[kMaxCh], high[kMaxCh];
        double peak = 0.0;
        for (int c = 0; c < C; ++c) {
            Chan& ch = ch_[c];
            low[c] = ch.lp2.process(ch.lp1.process(f[c]));
            high[c] = ch.hp2.process(ch.hp1.process(f[c]));
            peak = std::max(peak, std::fabs(double(low[c])));
        }

        // Linked dynamic gain (same on all channels, keeps the stereo image).
        linkedEnv_ = peak > linkedEnv_ ? peak + (linkedEnv_ - peak) * envAtt_ : peak + (linkedEnv_ - peak) * envRel_;
        double target = boost_;
        if (linkedEnv_ * boost_ > threshold_) target = std::max(1.0, threshold_ / linkedEnv_);
        gain_ = target + (gain_ - target) * (target < gain_ ? gainAtt_ : gainRel_);

        for (int c = 0; c < C; ++c) {
            Chan& ch = ch_[c];
            double y = low[c];
            if (hAmt > 0.0) {
                // Level-independent waveshaping: normalize by the envelope,
                // Chebyshev T2/T3 turn a sine into its 2nd/3rd harmonic,
                // then scale back. Clean, no fuzz on quiet passages.
                const double a = std::fabs(double(low[c]));
                ch.env = a > ch.env ? a : a + (ch.env - a) * hEnvRel_;
                double harm = 0.0;
                if (ch.env > 1e-6) {
                    const double u = std::clamp(low[c] / ch.env, -1.0, 1.0);
                    const double t2 = 2 * u * u - 1;
                    const double t3 = (4 * u * u - 3) * u;
                    harm = ch.env * (0.6 * t2 + 0.4 * t3);
                }
                harm = ch.hLp.process(ch.hHp.process(static_cast<float>(harm)));
                y += hAmt * harm;
            }
            f[c] = static_cast<float>(high[c] + gain_ * y);
        }
    }
}

// ----------------------------------------------------------- Stereo width

void applyStereoWidth(float* x, std::size_t frames, int channels, double width) {
    if (channels < 2 || std::fabs(width - 1.0) < 1e-6) return;
    const float w = static_cast<float>(std::clamp(width, 0.0, 2.0));
    for (std::size_t n = 0; n < frames; ++n) {
        float* f = x + n * channels;
        const float mid = 0.5f * (f[0] + f[1]);
        const float side = 0.5f * (f[0] - f[1]) * w;
        f[0] = mid + side;
        f[1] = mid - side;
    }
}

// ----------------------------------------------------------------- Reverb

namespace {
// Freeverb tunings at 44.1 kHz; scaled to the actual rate.
constexpr int kCombTuning[8] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};
constexpr int kAllPassTuning[4] = {556, 441, 341, 225};
constexpr int kStereoSpread = 23;
}  // namespace

void Reverb::prepare(double fs) {
    const double s = fs / 44100.0;
    for (int i = 0; i < kCombs; ++i) {
        combL_[i].buf.assign(std::max(1, int(kCombTuning[i] * s)), 0.0f);
        combR_[i].buf.assign(std::max(1, int((kCombTuning[i] + kStereoSpread) * s)), 0.0f);
    }
    for (int i = 0; i < kAllPasses; ++i) {
        apL_[i].buf.assign(std::max(1, int(kAllPassTuning[i] * s)), 0.0f);
        apR_[i].buf.assign(std::max(1, int((kAllPassTuning[i] + kStereoSpread) * s)), 0.0f);
    }
    reset();
}

void Reverb::set(double roomSize, double damping, double wet, double width) {
    roomSize = std::clamp(roomSize, 0.0, 1.0);
    damping = std::clamp(damping, 0.0, 1.0);
    wet = std::clamp(wet, 0.0, 1.0);
    width = std::clamp(width, 0.0, 1.0);
    feedback_ = static_cast<float>(0.7 + 0.28 * roomSize);
    damp1_ = static_cast<float>(damping * 0.4);
    damp2_ = 1.0f - damp1_;
    const float w = static_cast<float>(wet * 3.0);  // freeverb "scalewet"
    wet1_ = w * static_cast<float>(width / 2 + 0.5);
    wet2_ = w * static_cast<float>((1 - width) / 2);
    dry_ = static_cast<float>(1.0 - 0.5 * wet);
    active_ = wet > 0.0;
}

void Reverb::reset() {
    for (auto* arr : {combL_, combR_})
        for (int i = 0; i < kCombs; ++i) {
            std::fill(arr[i].buf.begin(), arr[i].buf.end(), 0.0f);
            arr[i].idx = 0;
            arr[i].store = 0;
        }
    for (auto* arr : {apL_, apR_})
        for (int i = 0; i < kAllPasses; ++i) {
            std::fill(arr[i].buf.begin(), arr[i].buf.end(), 0.0f);
            arr[i].idx = 0;
        }
}

void Reverb::processStereo(float* x, std::size_t frames) {
    if (!active_) return;
    constexpr float kFixedGain = 0.015f;
    for (std::size_t n = 0; n < frames; ++n) {
        const float inL = x[2 * n], inR = x[2 * n + 1];
        const float input = (inL + inR) * kFixedGain;
        float outL = 0, outR = 0;
        for (int i = 0; i < kCombs; ++i) {
            outL += combL_[i].process(input, feedback_, damp1_, damp2_);
            outR += combR_[i].process(input, feedback_, damp1_, damp2_);
        }
        for (int i = 0; i < kAllPasses; ++i) {
            outL = apL_[i].process(outL);
            outR = apR_[i].process(outR);
        }
        x[2 * n] = outL * wet1_ + outR * wet2_ + inL * dry_;
        x[2 * n + 1] = outR * wet1_ + outL * wet2_ + inR * dry_;
    }
}

}  // namespace aeq
