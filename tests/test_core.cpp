// Minimal self-contained tests (no external framework).
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "aeq/processor.h"

using namespace aeq;

static int g_failed = 0;
static int g_passed = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (cond) ++g_passed;                                                    \
        else { ++g_failed; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)

#define CHECK_NEAR(a, b, tol) CHECK(std::fabs((a) - (b)) <= (tol))

static double magDb(const BiquadCoeffs& c, double f, double fs) {
    return 20.0 * std::log10(std::abs(c.response(f, fs)));
}

static void testBiquadDesign() {
    const double fs = 48000;
    auto pk = BiquadCoeffs::design({FilterType::Peaking, 1000, 6.0, 1.0, true}, fs);
    CHECK_NEAR(magDb(pk, 1000, fs), 6.0, 0.01);
    CHECK_NEAR(magDb(pk, 20, fs), 0.0, 0.05);
    CHECK_NEAR(magDb(pk, 20000, fs), 0.0, 0.1);

    auto ls = BiquadCoeffs::design({FilterType::LowShelf, 100, 8.0, 0.7071, true}, fs);
    CHECK_NEAR(magDb(ls, 10, fs), 8.0, 0.1);
    CHECK_NEAR(magDb(ls, 100, fs), 4.0, 0.1);  // half gain at corner
    CHECK_NEAR(magDb(ls, 10000, fs), 0.0, 0.05);

    auto hs = BiquadCoeffs::design({FilterType::HighShelf, 5000, -6.0, 0.7071, true}, fs);
    CHECK_NEAR(magDb(hs, 20000, fs), -6.0, 0.3);
    CHECK_NEAR(magDb(hs, 50, fs), 0.0, 0.05);

    auto lp = BiquadCoeffs::design({FilterType::LowPass, 1000, 0, 0.7071, true}, fs);
    CHECK_NEAR(magDb(lp, 1000, fs), -3.01, 0.05);
    CHECK(magDb(lp, 10000, fs) < -35.0);

    auto hp = BiquadCoeffs::design({FilterType::HighPass, 100, 0, 0.7071, true}, fs);
    CHECK_NEAR(magDb(hp, 100, fs), -3.01, 0.05);
    CHECK(magDb(hp, 10, fs) < -35.0);

    auto off = BiquadCoeffs::design({FilterType::Peaking, 1000, 12.0, 1.0, false}, fs);
    CHECK_NEAR(magDb(off, 1000, fs), 0.0, 1e-9);
}

// Measure steady-state gain of the processor for a sine at `freq`.
static double measureGainDb(Processor& proc, double freq, double fs, int channels, double amp = 0.1) {
    const int frames = static_cast<int>(fs);  // 1 s
    std::vector<float> buf(static_cast<std::size_t>(frames) * channels);
    for (int n = 0; n < frames; ++n) {
        const float s = static_cast<float>(amp * std::sin(2 * 3.14159265358979 * freq * n / fs));
        for (int c = 0; c < channels; ++c) buf[n * channels + c] = s;
    }
    proc.process(buf.data(), frames);
    // RMS of the last half second (after transients).
    double acc = 0;
    int cnt = 0;
    for (int n = frames / 2; n < frames; ++n) {
        acc += double(buf[n * channels]) * buf[n * channels];
        ++cnt;
    }
    const double rms = std::sqrt(acc / cnt);
    return 20.0 * std::log10(rms / (amp / std::sqrt(2.0)));
}

static void testProcessorMatchesResponse() {
    const double fs = 48000;
    Profile p;
    p.graphicDb = {6, 0, 0, 0, -4, 0, 0, 3, 0, 0};
    p.limiter = false;

    const std::vector<double> freqs = {31, 500, 4000, 10000};
    const auto expected = profileResponseDb(p, fs, freqs);
    for (std::size_t i = 0; i < freqs.size(); ++i) {
        Processor proc;
        proc.setProfile(p);
        proc.prepare(fs, 2, 512);
        CHECK_NEAR(measureGainDb(proc, freqs[i], fs, 2), expected[i], 0.2);
    }
}

static void testFlatIsTransparent() {
    Processor proc;
    Profile p;  // Flat, limiter on with -1 dB ceiling, signal is far below
    proc.setProfile(p);
    proc.prepare(44100, 2, 256);
    CHECK_NEAR(measureGainDb(proc, 1000, 44100, 2), 0.0, 0.01);
}

static void testMonoAndSurround() {
    Profile p;
    p.bassBoostDb = 6;
    p.stereoWidth = 1.5;
    p.crossfeed = 0.5;
    p.limiter = false;
    const double expected = profileResponseDb(p, 48000, {40})[0];
    for (int ch : {1, 6}) {
        Processor proc;
        proc.setProfile(p);
        proc.prepare(48000, ch, 128);
        // For mono, stereo fx are skipped; for 6ch with identical channels,
        // width/crossfeed keep a centered signal centered (crossfeed is
        // loudness-normalized, so only an approximate check).
        const double g = measureGainDb(proc, 40, 48000, ch);
        CHECK_NEAR(g, expected, ch == 1 ? 0.2 : 1.5);
    }
}

static void testLimiterCeiling() {
    Processor proc;
    Profile p;
    p.preampDb = 12.0;  // drive hard into the limiter
    p.limiterCeilingDb = -1.0;
    proc.setProfile(p);
    proc.prepare(48000, 2, 1024);

    const int frames = 48000;
    std::vector<float> buf(frames * 2);
    for (int n = 0; n < frames; ++n) {
        // Bursts + sine, includes sudden transients.
        float s = static_cast<float>(0.9 * std::sin(2 * 3.14159265 * 220 * n / 48000.0));
        if ((n / 4800) % 2) s *= 0.1f;
        buf[2 * n] = buf[2 * n + 1] = s;
    }
    proc.process(buf.data(), frames);
    float peak = 0;
    for (float v : buf) peak = std::max(peak, std::fabs(v));
    CHECK(peak <= std::pow(10.0f, -1.0f / 20.0f) + 1e-6f);
    CHECK(peak > 0.8f);  // and it's not just silencing everything
    CHECK(proc.latencyFrames() > 0);
}

static void testLoudnessEq() {
    Processor proc;
    Profile p;
    p.loudnessEq = true;
    p.loudnessTargetDb = -20.0;
    p.loudnessMaxGainDb = 12.0;
    p.limiter = false;
    proc.setProfile(p);
    proc.prepare(48000, 2, 1024);

    // Quiet input (~ -33 dB RMS) for 8 s -> should be raised towards target.
    const int frames = 48000 * 8;
    std::vector<float> buf(frames * 2);
    for (int n = 0; n < frames; ++n)
        buf[2 * n] = buf[2 * n + 1] = static_cast<float>(0.03 * std::sin(2 * 3.14159265 * 300 * n / 48000.0));
    proc.process(buf.data(), frames);
    CHECK(proc.loudnessGainDb() > 9.0);
    CHECK(proc.loudnessGainDb() <= 12.0 + 1e-6);

    // Silence must not be amplified.
    Processor proc2;
    proc2.setProfile(p);
    proc2.prepare(48000, 2, 1024);
    std::vector<float> sil(48000 * 2 * 4, 0.0f);
    sil[0] = 1e-7f;
    proc2.process(sil.data(), 48000 * 4);
    CHECK(proc2.loudnessGainDb() <= 0.01);
}

static void testParametricImport() {
    const std::string text =
        "# AutoEQ style\n"
        "Preamp: -6.4 dB\n"
        "Filter 1: ON LSC Fc 105 Hz Gain 6.0 dB Q 0.70\n"
        "Filter 2: ON PK Fc 2900 Hz Gain -3.5 dB Q 2.10\n"
        "Filter 3: OFF HSC Fc 10000 Hz Gain 2.0 dB Q 0.70\n"
        "Filter 4: ON XYZ Fc 100 Hz\n"
        "Filter 5: ON HP Fc 20 Hz\n";
    Profile p;
    std::vector<std::string> warnings;
    CHECK(parseParametricEq(text, p, &warnings));
    CHECK_NEAR(p.preampDb, -6.4, 1e-9);
    CHECK(p.parametric.size() == 4);
    CHECK(warnings.size() == 1);
    CHECK(p.parametric[0].type == FilterType::LowShelf);
    CHECK_NEAR(p.parametric[1].freq, 2900, 1e-9);
    CHECK_NEAR(p.parametric[1].q, 2.1, 1e-9);
    CHECK(!p.parametric[2].enabled);
    CHECK(p.parametric[3].type == FilterType::HighPass);

    // Round trip.
    Profile q;
    CHECK(parseParametricEq(writeParametricEq(p), q));
    CHECK(q.parametric.size() == p.parametric.size());
    CHECK_NEAR(q.parametric[1].gainDb, -3.5, 1e-9);

    Profile r;
    CHECK(!parseParametricEq("hello world\n", r));
}

static void testSuggestedPreamp() {
    Profile p;
    p.graphicDb = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    CHECK_NEAR(suggestedPreampDb(p), 0.0, 1e-9);
    p.bassBoostDb = 9.0;
    CHECK_NEAR(suggestedPreampDb(p), -9.0, 0.2);
}

static void testPresetsAreSane() {
    for (const auto& p : builtinPresets()) {
        Processor proc;
        proc.setProfile(p);
        proc.prepare(48000, 2, 512);
        std::vector<float> buf(48000 * 2);
        for (int n = 0; n < 48000; ++n)
            buf[2 * n] = buf[2 * n + 1] =
                static_cast<float>(0.5 * std::sin(2 * 3.14159265 * 100 * n / 48000.0));
        proc.process(buf.data(), 48000);
        bool finite = true;
        float peak = 0;
        for (float v : buf) {
            finite = finite && std::isfinite(v);
            peak = std::max(peak, std::fabs(v));
        }
        CHECK(finite);
        CHECK(peak <= 0.9f);
        if (!finite || peak > 0.9f) std::printf("  preset: %s\n", p.name.c_str());
    }
}

static void testReverbEnvironment() {
    Processor proc;
    Profile p;
    p.reverb = environmentPreset(Environment::ConcertHall);
    p.limiter = false;
    proc.setProfile(p);
    proc.prepare(48000, 2, 512);
    // Impulse then silence -> there must be a tail.
    std::vector<float> buf(48000 * 2, 0.0f);
    buf[0] = buf[1] = 0.5f;
    proc.process(buf.data(), 48000);
    double tail = 0;
    for (int n = 4800; n < 48000; ++n) tail += std::fabs(buf[2 * n]);
    CHECK(tail > 0.01);
}

static void testLiveProfileChange() {
    Processor proc;
    Profile flat;
    flat.limiter = false;
    proc.setProfile(flat);
    proc.prepare(48000, 2, 512);
    CHECK_NEAR(measureGainDb(proc, 1000, 48000, 2), 0.0, 0.05);
    Profile loud = flat;
    loud.preampDb = -6.0;
    proc.setProfile(loud);  // picked up on next block
    CHECK_NEAR(measureGainDb(proc, 1000, 48000, 2), -6.0, 0.05);
    proc.setBypass(true);
    CHECK_NEAR(measureGainDb(proc, 1000, 48000, 2), 0.0, 1e-4);
}

static void testProfileRoundTrip() {
    Profile p;
    p.name = "My: headphones";
    p.bypass = true;
    p.preampDb = -3.5;
    p.graphicDb = {1, 2, 3, 4, 5, -1, -2, -3, -4, -5};
    p.bassBoostDb = 6;
    p.bassBoostFreq = 80;
    p.clarityDb = 2;
    p.stereoWidth = 1.25;
    p.crossfeed = 0.4;
    p.reverb = environmentPreset(Environment::Cave);
    p.loudnessEq = true;
    p.loudnessTargetDb = -20;
    p.loudnessMaxGainDb = 9;
    p.limiter = false;
    p.limiterCeilingDb = -2;
    p.outputDb = -1;
    p.parametric.push_back({FilterType::Notch, 1234.5, 0, 4.25, true});

    Profile q;
    std::vector<std::string> warn;
    CHECK(parseProfile(writeProfile(p), q, &warn));
    CHECK(warn.empty());
    CHECK(q.name == p.name);
    CHECK(q.bypass);
    CHECK_NEAR(q.preampDb, -3.5, 1e-9);
    for (int i = 0; i < 10; ++i) CHECK_NEAR(q.graphicDb[i], p.graphicDb[i], 1e-9);
    CHECK_NEAR(q.bassBoostDb, 6, 1e-9);
    CHECK_NEAR(q.bassBoostFreq, 80, 1e-9);
    CHECK_NEAR(q.clarityDb, 2, 1e-9);
    CHECK_NEAR(q.stereoWidth, 1.25, 1e-9);
    CHECK_NEAR(q.crossfeed, 0.4, 1e-9);
    CHECK(q.reverb.preset == Environment::Cave);
    CHECK_NEAR(q.reverb.wet, p.reverb.wet, 1e-9);
    CHECK(q.loudnessEq);
    CHECK_NEAR(q.loudnessTargetDb, -20, 1e-9);
    CHECK_NEAR(q.loudnessMaxGainDb, 9, 1e-9);
    CHECK(!q.limiter);
    CHECK_NEAR(q.limiterCeilingDb, -2, 1e-9);
    CHECK_NEAR(q.outputDb, -1, 1e-9);
    CHECK(q.parametric.size() == 1);
    CHECK(q.parametric[0].type == FilterType::Notch);
    CHECK_NEAR(q.parametric[0].freq, 1234.5, 1e-9);
    CHECK_NEAR(q.parametric[0].q, 4.25, 1e-9);

    // A plain AutoEQ file is a valid profile.
    Profile r;
    CHECK(parseProfile("Preamp: -6.5 dB\nFilter 1: ON LSC Fc 105 Hz Gain 5.6 dB Q 0.70\n", r));
    CHECK(r.parametric.size() == 1);
    CHECK(!r.bypass);

    // Bypass in the profile makes the processor transparent.
    Processor proc;
    Profile b;
    b.preampDb = -12;
    b.bypass = true;
    proc.setProfile(b);
    proc.prepare(48000, 2, 256);
    CHECK_NEAR(measureGainDb(proc, 1000, 48000, 2), 0.0, 1e-4);
}

int main() {
    testProfileRoundTrip();
    testBiquadDesign();
    testProcessorMatchesResponse();
    testFlatIsTransparent();
    testMonoAndSurround();
    testLimiterCeiling();
    testLoudnessEq();
    testParametricImport();
    testSuggestedPreamp();
    testPresetsAreSane();
    testReverbEnvironment();
    testLiveProfileChange();
    std::printf("%d passed, %d failed\n", g_passed, g_failed);
    return g_failed == 0 ? 0 : 1;
}
