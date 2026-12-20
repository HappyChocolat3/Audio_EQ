#include "wav.h"

#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>

namespace {

uint32_t u32(const unsigned char* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24); }
uint16_t u16(const unsigned char* p) { return uint16_t(p[0] | (p[1] << 8)); }

void put32(std::ofstream& f, uint32_t v) {
    unsigned char b[4] = {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)};
    f.write(reinterpret_cast<char*>(b), 4);
}
void put16(std::ofstream& f, uint16_t v) {
    unsigned char b[2] = {uint8_t(v), uint8_t(v >> 8)};
    f.write(reinterpret_cast<char*>(b), 2);
}

}  // namespace

bool readWav(const std::string& path, WavData& out, std::string& error) {
    std::ifstream f(path, std::ios::binary);
    if (!f) { error = "cannot open " + path; return false; }
    std::vector<unsigned char> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (d.size() < 12 || std::memcmp(d.data(), "RIFF", 4) || std::memcmp(d.data() + 8, "WAVE", 4)) {
        error = "not a RIFF/WAVE file";
        return false;
    }
    int fmtTag = 0, bits = 0;
    bool haveFmt = false;
    std::size_t pos = 12;
    while (pos + 8 <= d.size()) {
        const uint32_t size = u32(&d[pos + 4]);
        const unsigned char* body = &d[pos + 8];
        if (pos + 8 + size > d.size()) { error = "truncated chunk"; return false; }
        if (!std::memcmp(&d[pos], "fmt ", 4) && size >= 16) {
            fmtTag = u16(body);
            out.channels = u16(body + 2);
            out.sampleRate = static_cast<int>(u32(body + 4));
            bits = u16(body + 14);
            if (fmtTag == 0xFFFE && size >= 26) fmtTag = u16(body + 24);  // extensible subformat
            haveFmt = true;
        } else if (!std::memcmp(&d[pos], "data", 4)) {
            if (!haveFmt) { error = "data before fmt"; return false; }
            if (out.channels < 1) { error = "bad channel count"; return false; }
            const int bps = bits / 8;
            const std::size_t count = size / bps;
            out.samples.resize(count);
            for (std::size_t i = 0; i < count; ++i) {
                const unsigned char* s = body + i * bps;
                float v;
                if (fmtTag == 3 && bits == 32) {
                    std::memcpy(&v, s, 4);
                } else if (fmtTag == 1 && bits == 16) {
                    v = int16_t(u16(s)) / 32768.0f;
                } else if (fmtTag == 1 && bits == 24) {
                    int32_t x = s[0] | (s[1] << 8) | (s[2] << 16);
                    if (x & 0x800000) x |= ~0xFFFFFF;
                    v = x / 8388608.0f;
                } else if (fmtTag == 1 && bits == 32) {
                    v = int32_t(u32(s)) / 2147483648.0f;
                } else {
                    error = "unsupported format (tag " + std::to_string(fmtTag) + ", " +
                            std::to_string(bits) + " bit)";
                    return false;
                }
                out.samples[i] = v;
            }
            out.samples.resize(count - count % out.channels);
            return true;
        }
        pos += 8 + size + (size & 1);
    }
    error = "no data chunk";
    return false;
}

bool writeWav(const std::string& path, const WavData& in, std::string& error) {
    std::ofstream f(path, std::ios::binary);
    if (!f) { error = "cannot write " + path; return false; }
    const uint32_t dataBytes = static_cast<uint32_t>(in.samples.size() * 4);
    f.write("RIFF", 4);
    put32(f, 36 + dataBytes);
    f.write("WAVEfmt ", 8);
    put32(f, 16);
    put16(f, 3);  // IEEE float
    put16(f, static_cast<uint16_t>(in.channels));
    put32(f, static_cast<uint32_t>(in.sampleRate));
    put32(f, static_cast<uint32_t>(in.sampleRate * in.channels * 4));
    put16(f, static_cast<uint16_t>(in.channels * 4));
    put16(f, 32);
    f.write("data", 4);
    put32(f, dataBytes);
    f.write(reinterpret_cast<const char*>(in.samples.data()), dataBytes);  // little-endian hosts
    return static_cast<bool>(f);
}
