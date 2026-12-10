#include "dsp/piano_hammer.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace phos::dsp::piano {

namespace {

constexpr int kOversample = 4;
constexpr double kTwoPi = 2.0 * std::numbers::pi;

// Delay line of outgoing waves: value written `delay` steps ago.
struct Delay {
    std::vector<double> buf;
    std::size_t pos = 0;
    explicit Delay(std::size_t n) : buf(std::max<std::size_t>(n, 1), 0.0) {}
    double read() const { return buf[pos]; }
    void write(double v) {
        buf[pos] = v;
        pos = (pos + 1) % buf.size();
    }
};

} // namespace

std::vector<float> hammer_force(const HammerSetup& h, double rate) {
    const double fs = rate * kOversample;
    const double dt = 1.0 / fs;
    // Round trips from the strike point to each end and back.
    Delay near(static_cast<std::size_t>(std::lround(2.0 * h.strike * 0.5 * h.period_s * fs)));
    Delay far(static_cast<std::size_t>(std::lround(2.0 * (1.0 - h.strike) * 0.5 * h.period_s * fs)));
    const double two_z = 2.0 * h.impedance;
    double xh = 0.0; // hammer position (towards the string), m
    double vh = h.velocity;
    double ys = 0.0; // string displacement at the strike point
    std::vector<double> force;
    const auto max_steps = static_cast<std::size_t>(0.030 * fs);
    const auto quiet_steps = static_cast<std::size_t>(0.002 * fs);
    std::size_t quiet = 0;
    bool touched = false;
    for (std::size_t n = 0; n < max_steps; ++n) {
        // Waves arriving back at the strike point, inverted by the fixed ends.
        const double in_near = -h.reflection * near.read();
        const double in_far = -h.reflection * far.read();
        const double compression = xh - ys;
        const double f = compression > 0.0 ? h.stiffness * std::pow(compression, h.exponent) : 0.0;
        // The string point moves with the arriving waves plus the force over 2Z; each side sends
        // on what arrived from the other side plus the force's share.
        const double vs = in_near + in_far + f / two_z;
        near.write(in_far + f / two_z);
        far.write(in_near + f / two_z);
        ys += vs * dt;
        vh -= f / h.mass_kg * dt; // symplectic Euler: velocity first, then position
        xh += vh * dt;
        force.push_back(f);
        touched = touched || f > 0.0;
        quiet = f > 0.0 ? 0 : quiet + 1;
        if (touched && quiet >= quiet_steps && vh < vs) {
            break; // the hammer has left the string and is moving away
        }
    }
    std::vector<float> out(force.size() / kOversample);
    for (std::size_t i = 0; i < out.size(); ++i) {
        double s = 0.0;
        for (int k = 0; k < kOversample; ++k) {
            s += force[i * kOversample + static_cast<std::size_t>(k)];
        }
        out[i] = static_cast<float>(s / kOversample);
    }
    return out;
}

HammerSetup hammer_for_key(int note, double hardness, double velocity_ms) {
    const double u = std::clamp((note - 21) / 87.0, 0.0, 1.0); // A0 .. C8
    const double h = std::clamp(hardness, 0.0, 1.0) - 0.5;
    HammerSetup s;
    s.mass_kg = 0.0115 - 0.0055 * u;
    s.exponent = 2.3 + 0.7 * u + 0.6 * h;
    const double force_at_1mm = 142.0 * std::exp2((note - 60) / 24.0) * std::exp2(2.0 * h);
    s.stiffness = force_at_1mm / std::pow(1e-3, s.exponent);
    // Per string about 1.6 kg/s (rising in the wound bass); the hammer strikes 1, 2 or 3 unisons.
    const int strings = note <= 32 ? 1 : note <= 48 ? 2 : 3;
    s.impedance = strings * 1.6 * std::max(1.0, std::exp2((48 - note) / 9.0));
    s.period_s = 1.0 / (440.0 * std::exp2((note - 69) / 12.0));
    s.velocity = velocity_ms;
    return s;
}

double layer_velocity(int layer, int layers) {
    const double t = layers > 1 ? static_cast<double>(layer) / (layers - 1) : 1.0;
    return 0.3 * std::pow(5.0 / 0.3, t);
}

std::vector<float> soundboard_response(double rate, double seconds, std::uint32_t seed) {
    const auto n = static_cast<std::size_t>(seconds * rate);
    std::vector<double> acc(n, 0.0);
    std::uint32_t r = seed;
    auto uniform = [&r] { // 0..1
        r = r * 1664525u + 1013904223u;
        return static_cast<double>(r >> 8) / 16777216.0;
    };
    // Modes, about one every 20 Hz, each placed randomly within its slot.
    for (double slot = 50.0; slot < 5000.0; slot += 20.0) {
        const double f = slot + 20.0 * uniform();
        if (f >= 0.45 * rate) {
            break;
        }
        const double level = (0.5 + uniform()) / std::sqrt(1.0 + (f / 1500.0) * (f / 1500.0));
        const double t60 = 0.4 * std::sqrt(100.0 / std::max(f, 100.0));
        const double decay = std::exp(-6.907755278982137 / (t60 * rate)); // 60 dB in t60
        const double phase = kTwoPi * uniform();
        const double w = kTwoPi * f / rate;
        double env = level;
        for (std::size_t i = 0; i < n && env > 1e-6; ++i) {
            acc[i] += env * std::sin(w * static_cast<double>(i) + phase);
            env *= decay;
        }
    }
    // The first few milliseconds also carry a diffuse, broadband part.
    double env = 0.3;
    const double decay = std::exp(-1.0 / (0.004 * rate));
    for (std::size_t i = 0; i < n && env > 1e-6; ++i) {
        acc[i] += env * (2.0 * uniform() - 1.0);
        env *= decay;
    }
    std::vector<float> out(n);
    std::transform(acc.begin(), acc.end(), out.begin(), [](double x) { return static_cast<float>(x); });
    return out;
}

} // namespace phos::dsp::piano
