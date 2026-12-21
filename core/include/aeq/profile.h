// Profile = complete set of sound settings for one output device.
// The whole point of the project: every device (laptop speakers, wired
// headphones, BT speaker, BT headset...) gets its own profile, applied
// automatically when the device becomes active.
#pragma once

#include <array>
#include <string>
#include <vector>

#include "aeq/biquad.h"

namespace aeq {

// ISO 10-band graphic EQ centres (same layout as Realtek HD Audio Manager).
inline constexpr std::array<double, 10> kGraphicBands = {
    31.0, 62.0, 125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0, 16000.0};

enum class Environment {
    Off,
    Room,
    LivingRoom,
    ConcertHall,
    Cave,
    Arena,
    Bathroom,
};

struct ReverbSettings {
    Environment preset = Environment::Off;
    double roomSize = 0.5;  // 0..1
    double damping = 0.5;   // 0..1
    double wet = 0.0;       // 0..1
    double width = 1.0;     // 0..1
};

struct Profile {
    std::string name = "Flat";

    // Pass audio through untouched (the "power button").
    bool bypass = false;

    double preampDb = 0.0;

    // Realtek-style 10-band graphic EQ (dB per band, -12..+12).
    std::array<double, 10> graphicDb{};

    // Free-form parametric EQ (AutoEQ / Equalizer APO compatible).
    std::vector<FilterParams> parametric;

    // "Bass Boost" (FxSound) — low shelf.
    double bassBoostDb = 0.0;     // 0..12
    double bassBoostFreq = 100.0;

    // Smart Bass: dynamic, crossover-based bass boost + psychoacoustic
    // harmonics. Doesn't need a preamp cut and doesn't mask vocals.
    double smartBassDb = 0.0;      // 0..12
    double smartBassFreq = 100.0;  // crossover, 40..250 Hz
    double bassHarmonics = 0.0;    // 0..1, "virtual bass" for small speakers

    // "Clarity"/"Fidelity" — gentle high shelf.
    double clarityDb = 0.0;       // 0..9

    // Stereo width: 0 = mono, 1 = unchanged, 2 = extra wide.
    double stereoWidth = 1.0;

    // Headphone crossfeed (0 = off, 1 = strong). Reduces "in-head" feel.
    double crossfeed = 0.0;

    ReverbSettings reverb;

    // Loudness equalization (Windows/Realtek feature): slow AGC.
    bool loudnessEq = false;
    double loudnessTargetDb = -18.0;  // RMS target, dBFS
    double loudnessMaxGainDb = 12.0;

    // Brick-wall limiter — protects against clipping after EQ boosts.
    bool limiter = true;
    double limiterCeilingDb = -1.0;

    double outputDb = 0.0;
};

// Fill reverb parameters from a named environment preset.
ReverbSettings environmentPreset(Environment env);

// Built-in presets (Flat, Bass, Rock, Pop, Voice, Movie, Gaming, ...).
std::vector<Profile> builtinPresets();

// Parse an Equalizer APO / AutoEQ "ParametricEQ.txt" file contents:
//   Preamp: -6.2 dB
//   Filter 1: ON PK Fc 105 Hz Gain -3.1 dB Q 0.70
//   Filter 2: ON LSC Fc 105 Hz Gain 5.0 dB Q 0.70
// Returns false if nothing usable was found. Lines that can't be parsed are
// reported in `warnings` (if non-null) and skipped.
bool parseParametricEq(const std::string& text, Profile& out,
                       std::vector<std::string>* warnings = nullptr);

// Serialize back to the same text format (parametric part + preamp).
std::string writeParametricEq(const Profile& p);

// Full profile text format: a superset of the Equalizer APO format above,
// so an AutoEQ file is also a valid profile file. Extra keys:
//   Name: Razer Kraken X
//   Bypass: off
//   Graphic: 0 0 0 0 0 0 0 0 0 0
//   BassBoost: 6 dB 100 Hz
//   SmartBass: 6 dB 100 Hz 0.4        (boost, crossover, harmonics 0..1)
//   Clarity: 2 dB
//   Width: 1.20
//   Crossfeed: 0.40
//   Environment: hall [roomSize damping wet width]
//   Loudness: on -18 dB 12 dB
//   Limiter: on -1 dB
//   Output: 0 dB
// Keys not present keep the value already in `out`.
bool parseProfile(const std::string& text, Profile& out, std::vector<std::string>* warnings = nullptr);
std::string writeProfile(const Profile& p);

}  // namespace aeq
