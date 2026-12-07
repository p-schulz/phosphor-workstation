#pragma once

#include <cstdint>
#include <vector>

// PIANO excitation (PLAN.md §7.3, M12 K4): the felt hammer and the soundboard. Runs on a worker
// thread when the excitation tables are built; allocates.

namespace phos::dsp::piano {

// A felt hammer striking a string, in SI units.
struct HammerSetup {
    double mass_kg = 0.0087;    // hammer mass (Chaigne & Askenfelt 1994: about 8.7 g at C4)
    double stiffness = 4.5e9;   // K in F = K·x^p, N/m^p
    double exponent = 2.5;      // p: felt stiffens as it compresses (Stulov 1995, without hysteresis)
    double impedance = 1.6;     // string wave impedance sqrt(T·mu), kg/s
    double strike = 1.0 / 8.0;  // strike point as a fraction of the speaking length
    double period_s = 1.0 / 261.6; // string period: when reflections from the ends return
    double velocity = 2.0;      // hammer speed at impact, m/s
    double reflection = 0.98;   // loss of a wave reflected at an end (and the string's own losses)
};

// Force on the string in newtons, one value per output sample at `rate`, from impact until the
// hammer has left and the force stayed zero for 2 ms (at most 30 ms). The model: the hammer's
// mass on the felt spring against a string point that moves with the force over twice the
// impedance plus the waves that return, inverted, from both ends (Hall 1986; J. O. Smith,
// Physical Audio Signal Processing, "Piano hammer modeling"). Simulated at 4 × rate (symplectic
// Euler), averaged down.
std::vector<float> hammer_force(const HammerSetup& h, double rate);

// The hammer for key `note` at HARDNESS `hardness` (0..1) and impact speed `velocity_ms`: mass
// 11.5 g (A0) to 6 g (C8), felt exponent 2.3 to 3.0, force at 1 mm compression 142 N at C4
// doubling every two octaves up, string impedance about 1.6 kg/s rising in the wound bass.
// HARDNESS scales the force at 1 mm by 0.5..2 and the exponent by ±0.3.
HammerSetup hammer_for_key(int note, double hardness, double velocity_ms);

// Impact speed of velocity layer `layer` of `layers`: 0.3 m/s (pp) to 5 m/s (ff), evenly in log.
double layer_velocity(int layer, int layers);

// A soundboard response of `seconds` at `rate`, generated: about 250 decaying modes between 50 Hz
// and 5 kHz (randomly spaced, falling level above ~1.5 kHz, T60 from 0.4 s at 100 Hz to ~0.06 s at
// 5 kHz) and a short burst of noise. Deterministic for a seed. Not normalised.
std::vector<float> soundboard_response(double rate, double seconds, std::uint32_t seed = 0x50f7b0a7u);

} // namespace phos::dsp::piano
