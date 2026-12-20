// aeq_cli — run a WAV file through the Audio_EQ chain. Lets you hear and
// test every effect without installing anything into Windows audio.
//
//   aeq_cli --list
//   aeq_cli in.wav out.wav --preset "Rock" --bass 4 --crossfeed 0.4
//   aeq_cli in.wav out.wav --peq "Sennheiser HD 600 ParametricEQ.txt"
//   aeq_cli --response --preset Bass          (prints the EQ curve)
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

#include "aeq/processor.h"
#include "wav.h"

using namespace aeq;

static void usage() {
    std::puts(
        "usage: aeq_cli <in.wav> <out.wav> [options]\n"
        "       aeq_cli --list | --response [options]\n"
        "options:\n"
        "  --preset NAME        built-in preset (see --list)\n"
        "  --peq FILE           import Equalizer APO / AutoEQ ParametricEQ.txt\n"
        "  --eq g1,g2,..,g10    10-band graphic EQ in dB (31 Hz .. 16 kHz)\n"
        "  --preamp DB          preamp (use 'auto' for automatic headroom)\n"
        "  --bass DB            bass boost\n"
        "  --clarity DB         treble clarity\n"
        "  --width X            stereo width 0..2\n"
        "  --crossfeed X        headphone crossfeed 0..1\n"
        "  --env NAME           room|living|hall|cave|arena|bathroom|off\n"
        "  --loudness           loudness equalization\n"
        "  --no-limiter         disable the output limiter");
}

static bool envFromName(const std::string& n, Environment& e) {
    if (n == "off") e = Environment::Off;
    else if (n == "room") e = Environment::Room;
    else if (n == "living") e = Environment::LivingRoom;
    else if (n == "hall") e = Environment::ConcertHall;
    else if (n == "cave") e = Environment::Cave;
    else if (n == "arena") e = Environment::Arena;
    else if (n == "bathroom") e = Environment::Bathroom;
    else return false;
    return true;
}

int main(int argc, char** argv) {
    if (argc < 2) { usage(); return 1; }

    std::string inPath, outPath;
    bool list = false, response = false, autoPreamp = false;
    Profile p;

    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) { std::fprintf(stderr, "missing value for %s\n", a.c_str()); std::exit(1); }
            return argv[++i];
        };
        if (a == "--list") list = true;
        else if (a == "--response") response = true;
        else if (a == "--preset") {
            const std::string name = next();
            bool found = false;
            for (const auto& pr : builtinPresets())
                if (pr.name == name) { p = pr; found = true; }
            if (!found) { std::fprintf(stderr, "unknown preset '%s' (try --list)\n", name.c_str()); return 1; }
        } else if (a == "--peq") {
            std::ifstream f(next());
            if (!f) { std::fprintf(stderr, "cannot open peq file\n"); return 1; }
            std::stringstream ss;
            ss << f.rdbuf();
            std::vector<std::string> warn;
            if (!parseParametricEq(ss.str(), p, &warn)) { std::fprintf(stderr, "no filters found\n"); return 1; }
            for (const auto& w : warn) std::fprintf(stderr, "warning: %s\n", w.c_str());
        } else if (a == "--eq") {
            std::stringstream ss(next());
            std::string tok;
            for (std::size_t b = 0; b < kGraphicBands.size() && std::getline(ss, tok, ','); ++b)
                p.graphicDb[b] = std::atof(tok.c_str());
        } else if (a == "--preamp") {
            const std::string v = next();
            if (v == "auto") autoPreamp = true;
            else p.preampDb = std::atof(v.c_str());
        } else if (a == "--bass") p.bassBoostDb = std::atof(next().c_str());
        else if (a == "--clarity") p.clarityDb = std::atof(next().c_str());
        else if (a == "--width") p.stereoWidth = std::atof(next().c_str());
        else if (a == "--crossfeed") p.crossfeed = std::atof(next().c_str());
        else if (a == "--env") {
            Environment e;
            if (!envFromName(next(), e)) { std::fprintf(stderr, "unknown environment\n"); return 1; }
            p.reverb = environmentPreset(e);
        } else if (a == "--loudness") p.loudnessEq = true;
        else if (a == "--no-limiter") p.limiter = false;
        else if (a == "-h" || a == "--help") { usage(); return 0; }
        else if (!a.empty() && a[0] == '-') { std::fprintf(stderr, "unknown option %s\n", a.c_str()); return 1; }
        else if (inPath.empty()) inPath = a;
        else outPath = a;
    }

    if (list) {
        for (const auto& pr : builtinPresets()) std::printf("%s\n", pr.name.c_str());
        return 0;
    }
    if (autoPreamp) {
        p.preampDb = 0;
        p.preampDb = suggestedPreampDb(p);
        std::fprintf(stderr, "auto preamp: %.1f dB\n", p.preampDb);
    }
    if (response) {
        std::vector<double> freqs;
        for (double f = 20; f <= 20000; f *= std::pow(2.0, 1.0 / 3.0)) freqs.push_back(f);
        const auto r = profileResponseDb(p, 48000, freqs);
        for (std::size_t i = 0; i < freqs.size(); ++i) {
            const int bar = static_cast<int>(std::lround((r[i] + 15) * 2));
            std::printf("%7.0f Hz %+6.1f dB |%s\n", freqs[i], r[i], std::string(std::max(bar, 0), '#').c_str());
        }
        return 0;
    }
    if (inPath.empty() || outPath.empty()) { usage(); return 1; }

    WavData wav;
    std::string err;
    if (!readWav(inPath, wav, err)) { std::fprintf(stderr, "read: %s\n", err.c_str()); return 1; }

    Processor proc;
    proc.setProfile(p);
    proc.prepare(wav.sampleRate, wav.channels, 1024);
    // Feed in device-sized blocks, like the real audio engine does (10 ms).
    const std::size_t block = static_cast<std::size_t>(wav.sampleRate / 100);
    const std::size_t frames = wav.samples.size() / wav.channels;
    for (std::size_t f = 0; f < frames; f += block)
        proc.process(wav.samples.data() + f * wav.channels, std::min(block, frames - f));

    if (!writeWav(outPath, wav, err)) { std::fprintf(stderr, "write: %s\n", err.c_str()); return 1; }
    std::fprintf(stderr, "%s: %d Hz, %d ch, %zu frames -> %s\n", inPath.c_str(), wav.sampleRate,
                 wav.channels, frames, outPath.c_str());
    return 0;
}
