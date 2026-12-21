#include "aeq/capi.h"

#include <algorithm>
#include <cstring>
#include <string>

#include "aeq/processor.h"
#include "aeq/profile.h"

using namespace aeq;

namespace {

void toC(const Profile& p, AeqProfile* o) {
    std::memset(o, 0, sizeof *o);
    std::strncpy(o->name, p.name.c_str(), AEQ_NAME_LEN - 1);
    o->bypass = p.bypass;
    o->preampDb = p.preampDb;
    for (int i = 0; i < 10; ++i) o->graphicDb[i] = p.graphicDb[i];
    o->bassBoostDb = p.bassBoostDb;
    o->bassBoostFreq = p.bassBoostFreq;
    o->smartBassDb = p.smartBassDb;
    o->smartBassFreq = p.smartBassFreq;
    o->bassHarmonics = p.bassHarmonics;
    o->clarityDb = p.clarityDb;
    o->stereoWidth = p.stereoWidth;
    o->crossfeed = p.crossfeed;
    o->environment = static_cast<int>(p.reverb.preset);
    o->reverbRoomSize = p.reverb.roomSize;
    o->reverbDamping = p.reverb.damping;
    o->reverbWet = p.reverb.wet;
    o->reverbWidth = p.reverb.width;
    o->loudnessEq = p.loudnessEq;
    o->loudnessTargetDb = p.loudnessTargetDb;
    o->loudnessMaxGainDb = p.loudnessMaxGainDb;
    o->limiter = p.limiter;
    o->limiterCeilingDb = p.limiterCeilingDb;
    o->outputDb = p.outputDb;
    o->numFilters = static_cast<int>(std::min<std::size_t>(p.parametric.size(), AEQ_MAX_FILTERS));
    for (int i = 0; i < o->numFilters; ++i) {
        const auto& f = p.parametric[i];
        o->filters[i] = {static_cast<int>(f.type), f.enabled ? 1 : 0, f.freq, f.gainDb, f.q};
    }
}

Profile fromC(const AeqProfile* o) {
    Profile p;
    p.name.assign(o->name, strnlen(o->name, AEQ_NAME_LEN));
    p.bypass = o->bypass != 0;
    p.preampDb = o->preampDb;
    for (int i = 0; i < 10; ++i) p.graphicDb[i] = o->graphicDb[i];
    p.bassBoostDb = o->bassBoostDb;
    p.bassBoostFreq = o->bassBoostFreq;
    p.smartBassDb = o->smartBassDb;
    p.smartBassFreq = o->smartBassFreq;
    p.bassHarmonics = o->bassHarmonics;
    p.clarityDb = o->clarityDb;
    p.stereoWidth = o->stereoWidth;
    p.crossfeed = o->crossfeed;
    p.reverb.preset = static_cast<Environment>(std::clamp(o->environment, 0, 6));
    p.reverb.roomSize = o->reverbRoomSize;
    p.reverb.damping = o->reverbDamping;
    p.reverb.wet = o->reverbWet;
    p.reverb.width = o->reverbWidth;
    p.loudnessEq = o->loudnessEq != 0;
    p.loudnessTargetDb = o->loudnessTargetDb;
    p.loudnessMaxGainDb = o->loudnessMaxGainDb;
    p.limiter = o->limiter != 0;
    p.limiterCeilingDb = o->limiterCeilingDb;
    p.outputDb = o->outputDb;
    const int n = std::clamp(o->numFilters, 0, AEQ_MAX_FILTERS);
    for (int i = 0; i < n; ++i) {
        const auto& f = o->filters[i];
        p.parametric.push_back({static_cast<FilterType>(std::clamp(f.type, 0, 7)), f.freq, f.gainDb, f.q, f.enabled != 0});
    }
    return p;
}

}  // namespace

extern "C" {

int aeq_api_version(void) { return AEQ_API_VERSION; }
int aeq_profile_size(void) { return static_cast<int>(sizeof(AeqProfile)); }

void aeq_profile_default(AeqProfile* out) {
    if (out) toC(Profile{}, out);
}

int aeq_profile_parse(const char* text, AeqProfile* inout) {
    if (!text || !inout) return 0;
    Profile p = fromC(inout);
    if (!parseProfile(text, p)) return 0;
    toC(p, inout);
    return 1;
}

int aeq_profile_write(const AeqProfile* p, char* buf, int cap) {
    if (!p) return 0;
    const std::string s = writeProfile(fromC(p));
    if (buf && cap > 0) {
        const std::size_t n = std::min<std::size_t>(s.size(), static_cast<std::size_t>(cap - 1));
        std::memcpy(buf, s.data(), n);
        buf[n] = '\0';
    }
    return static_cast<int>(s.size());
}

void aeq_profile_response(const AeqProfile* p, double fs, const double* freqs, double* outDb, int n) {
    if (!p || !freqs || !outDb || n <= 0) return;
    const auto r = profileResponseDb(fromC(p), fs, std::vector<double>(freqs, freqs + n));
    std::copy(r.begin(), r.end(), outDb);
}

double aeq_suggested_preamp(const AeqProfile* p) { return p ? suggestedPreampDb(fromC(p)) : 0.0; }

int aeq_preset_count(void) { return static_cast<int>(builtinPresets().size()); }

int aeq_preset_get(int index, AeqProfile* out) {
    const auto all = builtinPresets();
    if (!out || index < 0 || index >= static_cast<int>(all.size())) return 0;
    toC(all[index], out);
    return 1;
}

void aeq_profile_set_environment(AeqProfile* p, int environment) {
    if (!p) return;
    const ReverbSettings r = environmentPreset(static_cast<Environment>(std::clamp(environment, 0, 6)));
    p->environment = static_cast<int>(r.preset);
    p->reverbRoomSize = r.roomSize;
    p->reverbDamping = r.damping;
    p->reverbWet = r.wet;
    p->reverbWidth = r.width;
}

}  // extern "C"
