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

bool parseParametricEq(const std::string& text, Profile& out, std::vector<std::string>* warnings) {
    std::istringstream in(text);
    std::string line;
    bool any = false;
    std::vector<FilterParams> filters;
    double preamp = out.preampDb;
    int lineNo = 0;

    auto warn = [&](const std::string& msg) {
        if (warnings) warnings->push_back("line " + std::to_string(lineNo) + ": " + msg);
    };

    while (std::getline(in, line)) {
        ++lineNo;
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;

        const std::size_t colon = line.find(':');
        if (colon == std::string::npos) { warn("no ':' — skipped"); continue; }
        const std::string key = upper(trim(line.substr(0, colon)));
        std::istringstream rest(line.substr(colon + 1));
        std::vector<std::string> tok;
        for (std::string t; rest >> t;) tok.push_back(t);

        if (key == "PREAMP") {
            double v;
            if (!tok.empty() && parseNumber(tok[0], v)) { preamp = v; any = true; }
            else warn("bad preamp");
            continue;
        }
        if (key.rfind("FILTER", 0) != 0) { warn("unsupported command '" + key + "'"); continue; }

        // Filter N: ON|OFF TYPE Fc <f> Hz [Gain <g> dB] [Q <q>]
        if (tok.size() < 2) { warn("filter too short"); continue; }
        FilterParams f;
        f.enabled = upper(tok[0]) == "ON";
        if (!typeFromToken(tok[1], f.type)) { warn("unknown filter type '" + tok[1] + "'"); continue; }
        // Equalizer APO defaults when Q is omitted.
        f.q = 0.7071;
        bool haveFc = false;
        for (std::size_t i = 2; i + 1 < tok.size(); ++i) {
            const std::string k = upper(tok[i]);
            double v;
            if (k == "FC" && parseNumber(tok[i + 1], v)) { f.freq = v; haveFc = true; ++i; }
            else if (k == "GAIN" && parseNumber(tok[i + 1], v)) { f.gainDb = v; ++i; }
            else if (k == "Q" && parseNumber(tok[i + 1], v)) { f.q = v; ++i; }
        }
        if (!haveFc) { warn("filter without Fc"); continue; }
        filters.push_back(f);
        any = true;
    }

    if (!any) return false;
    out.preampDb = preamp;
    out.parametric = std::move(filters);
    return true;
}

std::string writeParametricEq(const Profile& p) {
    std::string s;
    char buf[160];
    std::snprintf(buf, sizeof buf, "Preamp: %.1f dB\n", p.preampDb);
    s += buf;
    int i = 1;
    for (const auto& f : p.parametric) {
        std::snprintf(buf, sizeof buf, "Filter %d: %s %s Fc %.0f Hz Gain %.1f dB Q %.2f\n", i++,
                      f.enabled ? "ON" : "OFF", tokenFromType(f.type), f.freq, f.gainDb, f.q);
        s += buf;
    }
    return s;
}

}  // namespace aeq
