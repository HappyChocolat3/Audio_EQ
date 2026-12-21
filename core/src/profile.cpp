#include "aeq/profile.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <sstream>

namespace aeq {

ReverbSettings environmentPreset(Environment env) {
    ReverbSettings r;
    r.preset = env;
    switch (env) {
        case Environment::Off:         r.wet = 0.0; break;
        case Environment::Room:        r.roomSize = 0.30; r.damping = 0.60; r.wet = 0.12; break;
        case Environment::LivingRoom:  r.roomSize = 0.45; r.damping = 0.70; r.wet = 0.15; break;
        case Environment::ConcertHall: r.roomSize = 0.85; r.damping = 0.35; r.wet = 0.25; break;
        case Environment::Cave:        r.roomSize = 0.95; r.damping = 0.15; r.wet = 0.35; break;
        case Environment::Arena:       r.roomSize = 0.90; r.damping = 0.45; r.wet = 0.30; break;
        case Environment::Bathroom:    r.roomSize = 0.35; r.damping = 0.05; r.wet = 0.30; break;
    }
    return r;
}

std::vector<Profile> builtinPresets() {
    std::vector<Profile> v;
    auto make = [&](const char* name, std::array<double, 10> g) {
        Profile p;
        p.name = name;
        p.graphicDb = g;
        v.push_back(p);
        return &v.back();
    };
    //                          31   62  125  250  500   1k   2k   4k   8k  16k
    make("Flat",              {  0,   0,   0,   0,   0,   0,   0,   0,   0,   0});
    make("Bass",              {  6,   5,   4,   2,   0,   0,   0,   0,   0,   0});
    {
        Profile* p = make("Smart Bass", {0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
        p->smartBassDb = 6.0;
        p->smartBassFreq = 100.0;
        p->bassHarmonics = 0.3;
    }
    make("Rock",              {  4,   3,   2,   0,  -1,  -1,   0,   2,   3,   4});
    make("Pop",               { -1,   1,   3,   4,   3,   0,  -1,  -1,   0,   1});
    make("Jazz",              {  3,   2,   1,   2,  -1,  -1,   0,   1,   2,   3});
    make("Classical",         {  3,   2,   1,   0,   0,   0,   0,   1,   2,   3});
    make("Electronic",        {  5,   4,   1,   0,  -2,   1,   0,   1,   4,   5});
    make("Voice / Podcast",   { -4,  -3,  -1,   1,   3,   4,   4,   2,   0,  -2});
    make("Treble",            {  0,   0,   0,   0,   0,   1,   2,   4,   5,   6});
    {
        Profile* p = make("Movie", {3, 3, 2, 0, 0, 1, 2, 2, 1, 1});
        p->loudnessEq = true;
        p->stereoWidth = 1.2;
    }
    {
        Profile* p = make("Gaming (footsteps)", {-2, -1, 0, 0, 1, 2, 4, 5, 3, 1});
        p->stereoWidth = 1.3;
    }
    {
        Profile* p = make("Night (quiet listening)", {2, 2, 1, 0, 0, 0, 0, 1, 1, 1});
        p->loudnessEq = true;
        p->loudnessTargetDb = -22.0;
    }
    {
        Profile* p = make("Headphones: natural", {0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
        p->crossfeed = 0.45;
    }
    {
        Profile* p = make("Small BT speaker", {-6, -2, 3, 2, 0, 0, 1, 1, 0, 0});
        // Small speakers can't reproduce deep bass; boosting the upper bass
        // and cutting sub-bass sounds fuller and avoids distortion.
        p->parametric.push_back({FilterType::HighPass, 55.0, 0.0, 0.7071, true});
        p->loudnessEq = true;
    }
    {
        // Creative Stage SE: compact soundbar, two full-range drivers, no
        // subwoofer. Not a measurement — a starting point built around
        // Smart Bass so the bass is big *without* burying vocals:
        //  * HPF protects the drivers from sub-bass they can't play anyway
        //    (the harmonics make it audible instead);
        //  * dynamic bass below 110 Hz, no global preamp cut needed;
        //  * a small cut at 250 Hz removes the "boom" that masks voices;
        //  * gentle presence + air so dialogue and detail stay in front.
        Profile* p = make("Creative Stage SE", {0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
        p->parametric.push_back({FilterType::HighPass, 50.0, 0.0, 0.7071, true});
        p->parametric.push_back({FilterType::Peaking, 250.0, -2.5, 1.2, true});
        p->parametric.push_back({FilterType::Peaking, 2800.0, 1.5, 0.9, true});
        p->parametric.push_back({FilterType::HighShelf, 9000.0, 1.5, 0.7071, true});
        p->smartBassDb = 7.0;
        p->smartBassFreq = 110.0;
        p->bassHarmonics = 0.45;
        p->preampDb = -1.0;
        p->stereoWidth = 1.35;
    }
    return v;
}

// ------------------------------------------------------ ParametricEQ.txt

namespace {

std::string trim(const std::string& s) {
    std::size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

std::string upper(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

bool typeFromToken(const std::string& t, FilterType& out) {
    const std::string u = upper(t);
    if (u == "PK" || u == "PEQ") { out = FilterType::Peaking; return true; }
    if (u == "LS" || u == "LSC") { out = FilterType::LowShelf; return true; }
    if (u == "HS" || u == "HSC") { out = FilterType::HighShelf; return true; }
    if (u == "LP" || u == "LPQ") { out = FilterType::LowPass; return true; }
    if (u == "HP" || u == "HPQ") { out = FilterType::HighPass; return true; }
    if (u == "NO") { out = FilterType::Notch; return true; }
    if (u == "BP") { out = FilterType::BandPass; return true; }
    if (u == "AP") { out = FilterType::AllPass; return true; }
    return false;
}

const char* tokenFromType(FilterType t) {
    switch (t) {
        case FilterType::Peaking: return "PK";
        case FilterType::LowShelf: return "LSC";
        case FilterType::HighShelf: return "HSC";
        case FilterType::LowPass: return "LPQ";
        case FilterType::HighPass: return "HPQ";
        case FilterType::Notch: return "NO";
        case FilterType::BandPass: return "BP";
        case FilterType::AllPass: return "AP";
    }
    return "PK";
}

bool parseNumber(const std::string& s, double& out) {
    try {
        std::size_t used = 0;
        out = std::stod(s, &used);
        return used > 0;
    } catch (...) {
        return false;
    }
}

}  // namespace

namespace {

const char* envName(Environment e) {
    switch (e) {
        case Environment::Off: return "off";
        case Environment::Room: return "room";
        case Environment::LivingRoom: return "living";
        case Environment::ConcertHall: return "hall";
        case Environment::Cave: return "cave";
        case Environment::Arena: return "arena";
        case Environment::Bathroom: return "bathroom";
    }
    return "off";
}

bool envFromName(const std::string& n, Environment& e) {
    const std::string l = upper(n);
    for (Environment c : {Environment::Off, Environment::Room, Environment::LivingRoom,
                          Environment::ConcertHall, Environment::Cave, Environment::Arena,
                          Environment::Bathroom})
        if (l == upper(envName(c))) { e = c; return true; }
    return false;
}

bool parseOnOff(const std::string& s, bool& out) {
    const std::string u = upper(s);
    if (u == "ON" || u == "YES" || u == "1" || u == "TRUE") { out = true; return true; }
    if (u == "OFF" || u == "NO" || u == "0" || u == "FALSE") { out = false; return true; }
    return false;
}

// full == false: only Preamp and Filter lines (AutoEQ import into an
// existing profile); everything else is reported as unsupported.
bool parseImpl(const std::string& text, Profile& out, std::vector<std::string>* warnings, bool full) {
    std::istringstream in(text);
    std::string line;
    bool any = false;
    Profile p = out;
    std::vector<FilterParams> filters;
    int lineNo = 0;

    auto warn = [&](const std::string& msg) {
        if (warnings) warnings->push_back("line " + std::to_string(lineNo) + ": " + msg);
    };

    while (std::getline(in, line)) {
        ++lineNo;
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;

        const std::size_t colon = line.find(':');
        if (colon == std::string::npos) { warn("no ':' - skipped"); continue; }
        const std::string key = upper(trim(line.substr(0, colon)));
        const std::string value = trim(line.substr(colon + 1));
        std::istringstream rest(value);
        std::vector<std::string> tok;
        for (std::string t; rest >> t;) tok.push_back(t);
        double v = 0, v2 = 0;
        auto num = [&](std::size_t i, double& o) { return i < tok.size() && parseNumber(tok[i], o); };

        if (key == "PREAMP") {
            if (num(0, v)) { p.preampDb = v; any = true; }
            else warn("bad preamp");
            continue;
        }
        if (key.rfind("FILTER", 0) == 0) {
            // Filter N: ON|OFF TYPE Fc <f> Hz [Gain <g> dB] [Q <q>]
            if (tok.size() < 2) { warn("filter too short"); continue; }
            FilterParams f;
            f.enabled = upper(tok[0]) == "ON";
            if (!typeFromToken(tok[1], f.type)) { warn("unknown filter type '" + tok[1] + "'"); continue; }
            f.q = 0.7071;  // Equalizer APO default when Q is omitted
            bool haveFc = false;
            for (std::size_t i = 2; i + 1 < tok.size(); ++i) {
                const std::string k = upper(tok[i]);
                if (k == "FC" && parseNumber(tok[i + 1], v)) { f.freq = v; haveFc = true; ++i; }
                else if (k == "GAIN" && parseNumber(tok[i + 1], v)) { f.gainDb = v; ++i; }
                else if (k == "Q" && parseNumber(tok[i + 1], v)) { f.q = v; ++i; }
            }
            if (!haveFc) { warn("filter without Fc"); continue; }
            filters.push_back(f);
            any = true;
            continue;
        }
        if (!full) { warn("unsupported command '" + key + "'"); continue; }

        bool b = false;
        if (key == "NAME") { p.name = value; any = true; }
        else if (key == "BYPASS") {
            if (!tok.empty() && parseOnOff(tok[0], b)) { p.bypass = b; any = true; } else warn("bad bypass");
        } else if (key == "GRAPHIC") {
            bool ok = true;
            for (std::size_t i = 0; i < kGraphicBands.size(); ++i) {
                if (num(i, v)) p.graphicDb[i] = std::clamp(v, -24.0, 24.0);
                else ok = false;
            }
            if (ok) any = true; else warn("graphic needs 10 values");
        } else if (key == "BASSBOOST") {
            // BassBoost: <gain> dB [<freq> Hz]
            if (num(0, v)) {
                p.bassBoostDb = std::clamp(v, 0.0, 18.0);
                for (std::size_t i = 1; i < tok.size(); ++i)
                    if (num(i, v2)) { p.bassBoostFreq = std::clamp(v2, 20.0, 500.0); break; }
                any = true;
            } else warn("bad bass boost");
        } else if (key == "SMARTBASS") {
            // SmartBass: <gain> dB [<freq> Hz] [<harmonics>]
            std::vector<double> nums;
            for (std::size_t i = 0; i < tok.size(); ++i)
                if (num(i, v)) nums.push_back(v);
            if (nums.empty()) { warn("bad smart bass"); continue; }
            p.smartBassDb = std::clamp(nums[0], 0.0, 18.0);
            if (nums.size() >= 2) p.smartBassFreq = std::clamp(nums[1], 40.0, 250.0);
            if (nums.size() >= 3) p.bassHarmonics = std::clamp(nums[2], 0.0, 1.0);
            any = true;
        } else if (key == "CLARITY") {
            if (num(0, v)) { p.clarityDb = std::clamp(v, 0.0, 12.0); any = true; } else warn("bad clarity");
        } else if (key == "WIDTH") {
            if (num(0, v)) { p.stereoWidth = std::clamp(v, 0.0, 2.0); any = true; } else warn("bad width");
        } else if (key == "CROSSFEED") {
            if (num(0, v)) { p.crossfeed = std::clamp(v, 0.0, 1.0); any = true; } else warn("bad crossfeed");
        } else if (key == "ENVIRONMENT") {
            // Environment: <name> [roomSize damping wet width]
            Environment e;
            if (tok.empty() || !envFromName(tok[0], e)) { warn("unknown environment"); continue; }
            p.reverb = environmentPreset(e);
            double r[4];
            if (num(1, r[0]) && num(2, r[1]) && num(3, r[2]) && num(4, r[3])) {
                p.reverb.roomSize = r[0];
                p.reverb.damping = r[1];
                p.reverb.wet = r[2];
                p.reverb.width = r[3];
            }
            any = true;
        } else if (key == "LOUDNESS") {
            // Loudness: on|off [target dB] [max gain dB]
            if (tok.empty() || !parseOnOff(tok[0], b)) { warn("bad loudness"); continue; }
            p.loudnessEq = b;
            std::vector<double> nums;
            for (std::size_t i = 1; i < tok.size(); ++i)
                if (num(i, v)) nums.push_back(v);
            if (nums.size() >= 1) p.loudnessTargetDb = std::clamp(nums[0], -40.0, -6.0);
            if (nums.size() >= 2) p.loudnessMaxGainDb = std::clamp(nums[1], 0.0, 24.0);
            any = true;
        } else if (key == "LIMITER") {
            // Limiter: on|off [ceiling dB]
            if (tok.empty() || !parseOnOff(tok[0], b)) { warn("bad limiter"); continue; }
            p.limiter = b;
            if (num(1, v)) p.limiterCeilingDb = std::clamp(v, -24.0, 0.0);
            any = true;
        } else if (key == "OUTPUT") {
            if (num(0, v)) { p.outputDb = std::clamp(v, -40.0, 12.0); any = true; } else warn("bad output");
        } else {
            warn("unknown key '" + key + "'");
        }
    }

    if (!any) return false;
    // A profile file is a complete description: its filter list always
    // replaces the old one.
    if (full || !filters.empty()) p.parametric = std::move(filters);
    out = std::move(p);
    return true;
}

}  // namespace

bool parseParametricEq(const std::string& text, Profile& out, std::vector<std::string>* warnings) {
    Profile tmp = out;
    tmp.parametric.clear();
    if (!parseImpl(text, tmp, warnings, false)) return false;
    out.preampDb = tmp.preampDb;
    out.parametric = std::move(tmp.parametric);
    return true;
}

bool parseProfile(const std::string& text, Profile& out, std::vector<std::string>* warnings) {
    return parseImpl(text, out, warnings, true);
}

std::string writeParametricEq(const Profile& p) {
    std::string s;
    char buf[160];
    std::snprintf(buf, sizeof buf, "Preamp: %.1f dB\n", p.preampDb);
    s += buf;
    int i = 1;
    for (const auto& f : p.parametric) {
        std::snprintf(buf, sizeof buf, "Filter %d: %s %s Fc %.1f Hz Gain %.1f dB Q %.3f\n", i++,
                      f.enabled ? "ON" : "OFF", tokenFromType(f.type), f.freq, f.gainDb, f.q);
        s += buf;
    }
    return s;
}

std::string writeProfile(const Profile& p) {
    std::string s = "# Audio_EQ profile\n";
    char buf[200];
    auto line = [&](const char* fmt, auto... args) {
        std::snprintf(buf, sizeof buf, fmt, args...);
        s += buf;
        s += '\n';
    };
    std::string name = p.name;
    for (auto& c : name)
        if (c == '\n' || c == '\r') c = ' ';
    s += "Name: " + name + "\n";
    line("Bypass: %s", p.bypass ? "on" : "off");
    s += "Graphic:";
    for (double g : p.graphicDb) {
        std::snprintf(buf, sizeof buf, " %.1f", g);
        s += buf;
    }
    s += '\n';
    line("BassBoost: %.1f dB %.0f Hz", p.bassBoostDb, p.bassBoostFreq);
    line("SmartBass: %.1f dB %.0f Hz %.2f", p.smartBassDb, p.smartBassFreq, p.bassHarmonics);
    line("Clarity: %.1f dB", p.clarityDb);
    line("Width: %.2f", p.stereoWidth);
    line("Crossfeed: %.2f", p.crossfeed);
    line("Environment: %s %.2f %.2f %.2f %.2f", envName(p.reverb.preset), p.reverb.roomSize,
         p.reverb.damping, p.reverb.wet, p.reverb.width);
    line("Loudness: %s %.1f dB %.1f dB", p.loudnessEq ? "on" : "off", p.loudnessTargetDb,
         p.loudnessMaxGainDb);
    line("Limiter: %s %.1f dB", p.limiter ? "on" : "off", p.limiterCeilingDb);
    line("Output: %.1f dB", p.outputDb);
    s += writeParametricEq(p);
    return s;
}

}  // namespace aeq
