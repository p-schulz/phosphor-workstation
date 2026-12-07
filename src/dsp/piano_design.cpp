#include "dsp/piano_design.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace phos::dsp::piano {

namespace {

constexpr double kTwoPi = 2.0 * std::numbers::pi;
constexpr double kLn1000 = 6.907755278982137; // ln(10^3): 60 dB

double loop_delay(const StringCoefs& s, double w) {
    return s.delay + allpass_delay(s.thiran, w) + s.stages * allpass_delay(s.a, w) + loss_delay(s.loss.a1, w);
}

// Integer delay and Thiran coefficient so that the whole loop delays exactly 2π/w1 at w1.
void tune(StringCoefs& s, double w1) {
    const double rest = kTwoPi / w1 - s.stages * allpass_delay(s.a, w1) - loss_delay(s.loss.a1, w1);
    // Thiran's first order is best between 0.5 and 1.5 samples (Laakso et al. 1996).
    s.delay = std::max(1, static_cast<int>(std::floor(rest - 0.5)));
    const double d = rest - s.delay;
    // Phase delay falls as the coefficient rises: bisection.
    double lo = -0.999;
    double hi = 0.999;
    for (int i = 0; i < 40; ++i) { // 2^-40 of the range: far below a hundredth of a cent
        const double mid = 0.5 * (lo + hi);
        (allpass_delay(mid, w1) > d ? lo : hi) = mid;
    }
    s.thiran = 0.5 * (lo + hi);
}

// Worst partial error 2..10 (below 0.45 fs) in cents of a loop tuned to f1 with `stages` × `a`.
double worst_error(double f1, double b, double rate, int stages, double a) {
    StringCoefs s;
    s.stages = stages;
    s.a = a;
    s.loss.a1 = 0.0;
    tune(s, kTwoPi * f1 / rate);
    double worst = 0.0;
    for (int k = 2; k <= 10; ++k) {
        const double target = f1 * partial_ratio(k, b);
        if (target >= 0.45 * rate) {
            break;
        }
        worst = std::max(worst, std::fabs(1200.0 * std::log2(loop_partial_hz(s, k, rate) / target)));
    }
    return worst;
}

// Loss filter coefficients for per-pass gains g1 at w1 and g2 at w2 (g2 <= g1).
Loss fit_loss(double w1, double g1, double w2, double g2) {
    // The gain is g·(1 + a1) / |1 + a1·e^(-jw)|, so g1 / g2 = |1 + a1·e^(-jw2)| / |1 + a1·e^(-jw1)|,
    // which rises from 1 (a1 = 0) as a1 goes negative: bisection.
    auto mag = [](double a1, double w) { return std::sqrt(1.0 + 2.0 * a1 * std::cos(w) + a1 * a1); };
    const double want = std::clamp(g1 / g2, 1.0, 1e6);
    double lo = -0.999; // largest ratio
    double hi = 0.0;
    for (int i = 0; i < 60; ++i) {
        const double mid = 0.5 * (lo + hi);
        (mag(mid, w2) / mag(mid, w1) > want ? lo : hi) = mid;
    }
    Loss l;
    l.a1 = 0.5 * (lo + hi);
    l.g = std::min(0.999999, g1 * mag(l.a1, w1) / (1.0 + l.a1));
    return l;
}

// Per-pass gain that decays by 60 dB in t60 seconds for a loop delay of d samples.
double pass_gain(double d, double t60, double rate) { return std::exp(-kLn1000 * d / (rate * std::max(t60, 1e-3))); }

} // namespace

double inharmonicity(int note) {
    const double n = std::clamp(note, kLowKey, kHighKey);
    const double log_b = n >= 48.0 ? -3.7 + 0.0275 * (n - 48.0) : -3.7 - 0.011 * (48.0 - n);
    return std::pow(10.0, log_b);
}

double partial_ratio(int k, double b) {
    const double kk = static_cast<double>(k);
    return kk * std::sqrt(1.0 + b * kk * kk) / std::sqrt(1.0 + b);
}

double stretch_cents(int note, double inharm) {
    auto octave = [&](int lower) { // cents the octave from `lower` is wider than 2:1
        const double b = inharm * inharmonicity(lower);
        return 1200.0 * std::log2(std::sqrt((1.0 + 4.0 * b) / (1.0 + b)));
    };
    double c = 0.0;
    for (int n = 70; n <= note; ++n) {
        c += octave(n - 12) / 12.0; // the octave ending at n
    }
    for (int n = 68; n >= note; --n) {
        c -= octave(n) / 12.0; // the octave starting at n
    }
    return c;
}

int unison_strings(int note) { return note <= 32 ? 1 : note <= 48 ? 2 : 3; }

double base_t60_s(int note) { return std::clamp(24.0 * std::exp2(-(note - kLowKey) / 20.0), 0.5, 30.0); }

double allpass_delay(double a, double w) {
    if (w < 1e-9) {
        return (1.0 - a) / (1.0 + a);
    }
    return 1.0 - 2.0 / w * std::atan2(a * std::sin(w), 1.0 + a * std::cos(w));
}

double loss_delay(double a1, double w) {
    if (w < 1e-9) {
        return -a1 / (1.0 + a1);
    }
    return -std::atan2(a1 * std::sin(w), 1.0 + a1 * std::cos(w)) / w;
}

double loss_gain(double g, double a1, double w) {
    return g * (1.0 + a1) / std::sqrt(1.0 + 2.0 * a1 * std::cos(w) + a1 * a1);
}

Dispersion design_dispersion(double f1_hz, double b, double rate) {
    const double w1 = kTwoPi * f1_hz / rate;
    const double period = rate / f1_hz;
    Dispersion best;
    best.max_error_cents = worst_error(f1_hz, b, rate, 0, 0.0);
    if (best.max_error_cents < 1.0) {
        return best;
    }
    for (int m = 1; m <= kMaxStages; ++m) {
        // Most negative coefficient that still leaves at least 1.6 samples for delay and Thiran.
        double lo = -0.95;
        double hi = 0.0;
        if (m * allpass_delay(lo, w1) > period - 1.6) {
            double l = lo;
            double h = 0.0;
            for (int i = 0; i < 50; ++i) {
                const double mid = 0.5 * (l + h);
                (m * allpass_delay(mid, w1) > period - 1.6 ? l : h) = mid;
            }
            lo = h;
        }
        // Golden-section search on the worst error.
        constexpr double kInvPhi = 0.6180339887498949;
        double x1 = hi - kInvPhi * (hi - lo);
        double x2 = lo + kInvPhi * (hi - lo);
        double e1 = worst_error(f1_hz, b, rate, m, x1);
        double e2 = worst_error(f1_hz, b, rate, m, x2);
        for (int i = 0; i < 28; ++i) { // 0.618^28: 1e-6 of the coefficient range
            if (e1 < e2) {
                hi = x2;
                x2 = x1;
                e2 = e1;
                x1 = hi - kInvPhi * (hi - lo);
                e1 = worst_error(f1_hz, b, rate, m, x1);
            } else {
                lo = x1;
                x1 = x2;
                e1 = e2;
                x2 = lo + kInvPhi * (hi - lo);
                e2 = worst_error(f1_hz, b, rate, m, x2);
            }
        }
        const double a = e1 < e2 ? x1 : x2;
        const double e = std::min(e1, e2);
        if (e < best.max_error_cents) {
            best = {m, a, e};
        }
        if (best.max_error_cents < 1.0) {
            break;
        }
    }
    return best;
}

Loss design_loss(double w1, double d1, double t60_1, double w2, double d2, double t60_2, double rate) {
    return fit_loss(w1, pass_gain(d1, t60_1, rate), w2, pass_gain(d2, std::min(t60_2, t60_1), rate));
}

StringCoefs design_string(double f1_hz, const Dispersion& disp, double t60_s, double hf_ratio, double damper_s,
                          double rate) {
    StringCoefs s;
    s.stages = disp.stages;
    s.a = disp.a;
    const double w1 = kTwoPi * f1_hz / rate;
    // The second loss point: 4 kHz, or an octave above a high fundamental, below 0.45 fs.
    const double w2 = std::min(std::max(kTwoPi * 4000.0 / rate, 2.0 * w1), 0.9 * std::numbers::pi);
    s.loss = {};
    s.loss.a1 = 0.0;
    for (int pass = 0; pass < 2; ++pass) { // the loss filter's own delay moves the tuning a little
        tune(s, w1);
        const double d1 = loop_delay(s, w1);
        const double d2 = loop_delay(s, w2);
        s.loss = design_loss(w1, d1, t60_s, w2, d2, t60_s * hf_ratio, rate);
        const double damper = std::min(damper_s, t60_s);
        s.damper = design_loss(w1, d1, damper, w2, d2, std::min(damper, t60_s * hf_ratio), rate);
    }
    tune(s, w1);
    return s;
}

double loop_partial_hz(const StringCoefs& s, int k, double rate) {
    // Fixed point w = 2πk / D(w): D changes slowly with w, so it converges in a few steps.
    double w = kTwoPi * k / loop_delay(s, 0.0);
    for (int i = 0; i < 12; ++i) {
        w = std::min(kTwoPi * k / loop_delay(s, w), std::numbers::pi);
    }
    return w * rate / kTwoPi;
}

double loop_t60_s(const StringCoefs& s, double hz, double rate, bool damped) {
    const double w = kTwoPi * hz / rate;
    const Loss& l = damped ? s.damper : s.loss;
    const double g = loss_gain(l.g, l.a1, w);
    return kLn1000 * loop_delay(s, w) / (rate * -std::log(g));
}

} // namespace phos::dsp::piano
