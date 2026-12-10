#pragma once

#include <algorithm>
#include <cmath>
#include <numbers>

namespace phos::dsp {

// Radius of a two-pole resonator whose amplitude falls by 60 dB (a factor of 1000) in `t60_s`:
// r^(t60 * fs) = 10^-3.
inline double t60_radius(double t60_s, double sample_rate) {
    return std::pow(10.0, -3.0 / (std::max(t60_s, 1e-4) * sample_rate));
}

// One mode of a modal synthesis model: y[n] = 2r·cos(w)·y[n-1] − r²·y[n-2] + sin(w)·x[n], poles at
// r·e^(±jw). Its impulse response is r^n·sin((n+1)w), so a unit impulse rings at amplitude 1 whatever
// the frequency. Double precision: at 40 Hz and 48 kHz, cos(w) differs from 1 by 3.4e-6, and float
// would put the pitch several cents off. Frequency and radius can change while it rings (pitch bend,
// damper) without resetting the state.
class ModalResonator {
public:
    void set(double hz, double radius, double sample_rate) noexcept {
        w_ = 2.0 * std::numbers::pi * hz / sample_rate;
        r_ = radius;
        update();
    }
    void set_frequency(double hz, double sample_rate) noexcept {
        w_ = 2.0 * std::numbers::pi * hz / sample_rate;
        update();
    }
    void set_radius(double radius) noexcept {
        r_ = radius;
        update();
    }
    double radius() const noexcept { return r_; }
    void reset() noexcept {
        y1_ = 0.0;
        y2_ = 0.0;
    }
    double process(double x) noexcept {
        const double y = b1_ * y1_ + b2_ * y2_ + g_ * x;
        y2_ = y1_;
        y1_ = y;
        return y;
    }

private:
    void update() noexcept {
        b1_ = 2.0 * r_ * std::cos(w_);
        b2_ = -r_ * r_;
        g_ = std::sin(w_);
    }

    double w_ = 0.0;
    double r_ = 0.0;
    double b1_ = 0.0;
    double b2_ = 0.0;
    double g_ = 0.0;
    double y1_ = 0.0;
    double y2_ = 0.0;
};

// Magnetic (TINE) pickup: the flux through the coil as a function of the tine tip's distance u from
// the pole axis, in pole widths. It is even and largest on the axis, so a centred tine makes only
// even harmonics (the octave); off centre the slope gives the fundamental, and a large swing over the
// curve's knee gives the "bark". The coil voltage is the flux's time derivative.
inline double tine_flux(double u) noexcept { return 1.0 / (1.0 + u * u); }
// Largest |d flux / du|, at u = 1/sqrt(3): normalises the pickup gain.
inline constexpr double kTineFluxMaxSlope = 0.6495190528383290;

// Electrostatic (REED) pickup: the capacitance between reed and plate grows as the gap d − x shrinks,
// so the output follows x / (1 − a·x) (a = x_max / gap): nearly linear when soft, asymmetric when hard.
inline double reed_pickup(double x, double a) noexcept {
    const double limit = 0.9 / std::max(a, 1e-6);
    x = std::clamp(x, -limit, limit);
    return x / (1.0 - a * x);
}

} // namespace phos::dsp
