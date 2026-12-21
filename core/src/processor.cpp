#include "aeq/processor.h"

#include <algorithm>
#include <cmath>

namespace aeq {

namespace {
inline float dbToLinF(double db) { return static_cast<float>(std::pow(10.0, db / 20.0)); }
constexpr double kGraphicQ = 1.41;  // ~1 octave bands
}  // namespace

std::vector<FilterParams> profileFilters(const Profile& p) {
    std::vector<FilterParams> out;
    for (std::size_t i = 0; i < kGraphicBands.size(); ++i) {
        if (std::fabs(p.graphicDb[i]) < 1e-3) continue;
        out.push_back({FilterType::Peaking, kGraphicBands[i], p.graphicDb[i], kGraphicQ, true});
    }
    for (const auto& f : p.parametric)
        if (f.enabled) out.push_back(f);
    if (p.bassBoostDb > 1e-3)
        out.push_back({FilterType::LowShelf, p.bassBoostFreq, p.bassBoostDb, 0.7071, true});
    if (p.clarityDb > 1e-3)
        out.push_back({FilterType::HighShelf, 6000.0, p.clarityDb, 0.7071, true});
    return out;
}

std::vector<double> profileResponseDb(const Profile& p, double fs,
                                      const std::vector<double>& freqs) {
    std::vector<BiquadCoeffs> cs;
    for (const auto& f : profileFilters(p)) cs.push_back(BiquadCoeffs::design(f, fs));
    std::vector<double> out;
    out.reserve(freqs.size());
    for (double f : freqs) {
        double db = p.preampDb;
        for (const auto& c : cs) db += 20.0 * std::log10(std::max(std::abs(c.response(f, fs)), 1e-12));
        if (p.smartBassDb > 1e-3) db += SmartBass::responseDb(p.smartBassDb, p.smartBassFreq, f, fs);
        out.push_back(db);
    }
    return out;
}

double suggestedPreampDb(const Profile& p, double fs) {
    Profile q = p;
    q.preampDb = 0.0;
    q.smartBassDb = 0.0;  // dynamic, limits itself — needs no headroom
    std::vector<double> freqs;
    for (double f = 20.0; f <= 20000.0; f *= 1.02) freqs.push_back(f);
    const auto r = profileResponseDb(q, fs, freqs);
    const double peak = *std::max_element(r.begin(), r.end());
    return peak > 0.0 ? -peak : 0.0;
}

void Processor::prepare(double sampleRate, int channels, std::size_t maxFrames) {
    fs_ = sampleRate > 0 ? sampleRate : 48000.0;
    channels_ = std::clamp(channels, 1, kMaxChannels);
    maxFrames_ = std::max<std::size_t>(maxFrames, 64);
    stereoScratch_.assign(maxFrames_ * 2, 0.0f);

    smartBass_.prepare(fs_, channels_);
    crossfeed_.prepare(fs_);
    reverb_.prepare(fs_);
    loudness_.prepare(fs_, channels_);
    limiter_.prepare(fs_, channels_);

    {
        std::lock_guard<std::mutex> lock(pendingMutex_);
        if (dirty_.load()) {
            active_ = pending_;
            dirty_.store(false);
        }
    }
    rebuildFilters();
    for (auto& ch : filters_)
        for (auto& f : ch) f.reset();
}

void Processor::setProfile(const Profile& p) {
    std::lock_guard<std::mutex> lock(pendingMutex_);
    pending_ = p;
    dirty_.store(true, std::memory_order_release);
}

void Processor::applyPending() {
    if (!dirty_.load(std::memory_order_acquire)) return;
    std::unique_lock<std::mutex> lock(pendingMutex_, std::try_to_lock);
    if (!lock.owns_lock()) return;  // UI is writing right now; try next block
    // Profile contains std::string/std::vector; copying may allocate if the
    // new profile is larger. Swap instead to keep the audio thread clean:
    // the old profile's memory goes back to `pending_` and is freed by the UI.
    std::swap(active_, pending_);
    dirty_.store(false, std::memory_order_relaxed);
    lock.unlock();
    rebuildFilters();
}

void Processor::rebuildFilters() {
    const Profile& p = active_;
    numFilters_ = 0;
    auto add = [&](const FilterParams& f) {
        if (numFilters_ >= kMaxFilters) return;
        const BiquadCoeffs c = BiquadCoeffs::design(f, fs_);
        coeffs_[numFilters_] = c;
        // Keep filter state on update -> no clicks for small parameter changes.
        for (int ch = 0; ch < channels_; ++ch) filters_[ch][numFilters_].setCoeffs(c);
        ++numFilters_;
    };
    for (std::size_t i = 0; i < kGraphicBands.size(); ++i)
        if (std::fabs(p.graphicDb[i]) >= 1e-3)
            add({FilterType::Peaking, kGraphicBands[i], p.graphicDb[i], kGraphicQ, true});
    for (const auto& f : p.parametric)
        if (f.enabled) add(f);
    if (p.bassBoostDb > 1e-3) add({FilterType::LowShelf, p.bassBoostFreq, p.bassBoostDb, 0.7071, true});
    if (p.clarityDb > 1e-3) add({FilterType::HighShelf, 6000.0, p.clarityDb, 0.7071, true});

    preamp_ = dbToLinF(p.preampDb);
    output_ = dbToLinF(p.outputDb);
    smartBass_.set(p.smartBassDb, p.smartBassFreq, p.bassHarmonics);
    crossfeed_.setAmount(p.crossfeed);
    reverb_.set(p.reverb.roomSize, p.reverb.damping,
                p.reverb.preset == Environment::Off ? 0.0 : p.reverb.wet, p.reverb.width);
    loudness_.setTarget(p.loudnessTargetDb, p.loudnessMaxGainDb);
    limiter_.setCeilingDb(p.limiterCeilingDb);
}

void Processor::process(float* x, std::size_t frames) {
    applyPending();
    const Profile& p = active_;
    if (p.bypass || bypass_.load(std::memory_order_relaxed)) return;

    const int C = channels_;

    // Chunk so the stereo scratch buffer is always big enough.
    while (frames > 0) {
        const std::size_t n = std::min(frames, maxFrames_);

        // Preamp + EQ, per channel.
        for (std::size_t i = 0; i < n; ++i) {
            float* f = x + i * C;
            for (int c = 0; c < C; ++c) {
                float s = f[c] * preamp_;
                Biquad* chain = filters_[c];
                for (int k = 0; k < numFilters_; ++k) s = chain[k].process(s);
                f[c] = s;
            }
        }

        if (smartBass_.active()) {
            smartBass_.process(x, n);
            meterSmartBassDb_.store(smartBass_.currentBoostDb(), std::memory_order_relaxed);
        }

        // Stereo effects on the front pair.
        const bool stereoFx = C >= 2 && (std::fabs(p.stereoWidth - 1.0) > 1e-6 || p.crossfeed > 0.0 ||
                                         (p.reverb.preset != Environment::Off && p.reverb.wet > 0.0));
        if (stereoFx) {
            float* lr = x;
            if (C != 2) {
                lr = stereoScratch_.data();
                for (std::size_t i = 0; i < n; ++i) {
                    lr[2 * i] = x[i * C];
                    lr[2 * i + 1] = x[i * C + 1];
                }
            }
            applyStereoWidth(lr, n, 2, p.stereoWidth);
            crossfeed_.processStereo(lr, n);
            reverb_.processStereo(lr, n);
            if (C != 2) {
                for (std::size_t i = 0; i < n; ++i) {
                    x[i * C] = lr[2 * i];
                    x[i * C + 1] = lr[2 * i + 1];
                }
            }
        }

        if (p.loudnessEq) {
            loudness_.process(x, n);
            meterLoudnessDb_.store(loudness_.currentGainDb(), std::memory_order_relaxed);
        }

        if (output_ != 1.0f)
            for (std::size_t i = 0; i < n * C; ++i) x[i] *= output_;

        if (p.limiter) {
            limiter_.process(x, n);
            meterLimiterDb_.store(limiter_.currentGainReductionDb(), std::memory_order_relaxed);
        }

        x += n * C;
        frames -= n;
    }
}

}  // namespace aeq
