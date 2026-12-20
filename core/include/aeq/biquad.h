// Biquad filters (RBJ Audio EQ Cookbook), transposed direct form II.
#pragma once

#include <complex>

namespace aeq {

enum class FilterType {
    Peaking,
    LowShelf,
    HighShelf,
    LowPass,
    HighPass,
    Notch,
    BandPass,
    AllPass,
};

struct FilterParams {
    FilterType type = FilterType::Peaking;
    double freq = 1000.0;   // Hz
    double gainDb = 0.0;    // used by Peaking/LowShelf/HighShelf
    double q = 0.7071;      // Q (for shelves: slope-like, 0.7071 = classic)
    bool enabled = true;
};

struct BiquadCoeffs {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;  // normalized (a0 == 1)

    static BiquadCoeffs design(const FilterParams& p, double sampleRate);

    // Complex response H(e^jw) at frequency f.
    std::complex<double> response(double freq, double sampleRate) const;
};

// One filter, one channel. State kept in double to stay quiet at low frequencies.
class Biquad {
public:
    void setCoeffs(const BiquadCoeffs& c) { c_ = c; }
    const BiquadCoeffs& coeffs() const { return c_; }
    void reset() { z1_ = z2_ = 0.0; }

    inline float process(float in) {
        const double x = in;
        const double y = c_.b0 * x + z1_;
        z1_ = c_.b1 * x - c_.a1 * y + z2_;
        z2_ = c_.b2 * x - c_.a2 * y;
        return static_cast<float>(y);
    }

private:
    BiquadCoeffs c_;
    double z1_ = 0.0, z2_ = 0.0;
};

}  // namespace aeq
