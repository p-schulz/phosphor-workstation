#pragma once

#include <array>
#include <cstddef>

// Coefficient design for PIANO's waveguide strings (PLAN.md §7.3, M12 K3). Runs on the UI thread
// when a snapshot is built; voices only copy the result. Nothing here allocates.
//
// One string is a single delay loop: delay line of N samples → one-pole loss filter → M identical
// first-order allpasses (dispersion: stiffness makes high partials sharp) → first-order Thiran
// allpass (the fractional part of the tuning) → back into the delay line. Partial k sounds where
// the loop's phase delay D(w) satisfies w·D(w) = 2πk (J. O. Smith, Physical Audio Signal Processing;
// Van Duyne & Smith 1994 for allpass dispersion; Rauhala & Välimäki 2006 for tuning it per key).

namespace phos::dsp::piano {

inline constexpr int kLowKey = 21;    // A0
inline constexpr int kHighKey = 108;  // C8
inline constexpr int kMaxStages = 10; // dispersion allpasses per string
inline constexpr int kMaxLoops = 3;   // string loops per key

// Inharmonicity coefficient B of key `note` (MIDI). An own smooth fit to the shape of published
// measurements (Fletcher, Blackham & Stratton 1962; Fletcher 1964): about 1e-4 for the wound bass
// strings, ~4e-4 around middle C, rising to ~1e-2 in the top octave.
double inharmonicity(int note);

// Partial k of a stiff string over its first: k·sqrt(1 + B·k²) / sqrt(1 + B) (Fletcher 1964).
double partial_ratio(int k, double b);

// Stretched tuning: cents of key `note` above equal temperament (A4 = 440 Hz) when every octave
// is tuned so that its upper note meets the lower note's second partial: the upper note sits
// 1200·log2(sqrt((1 + 4B) / (1 + B))) cents above a pure octave, spread evenly over the 12
// semitones and accumulated from A4 outwards. `inharm` scales B. Gives the Railsback curve's shape.
double stretch_cents(int note, double inharm);

// String loops per key: 1 string in the bass (to key 32), 2 to key 48, 3 above (PLAN.md §7.3).
int unison_strings(int note);

// T60 of the fundamental in seconds for DECAY 1.
double base_t60_s(int note);

// Phase delay in samples at normalised frequency w (radians per sample):
// first-order allpass (a + z^-1) / (1 + a·z^-1),
double allpass_delay(double a, double w);
// one-pole loss filter g·(1 + a1) / (1 + a1·z^-1).
double loss_delay(double a1, double w);
double loss_gain(double g, double a1, double w);

struct Dispersion {
    int stages = 0;               // 0..kMaxStages
    double a = 0.0;               // allpass coefficient, -1 < a <= 0
    double max_error_cents = 0.0; // worst partial 2..10 below 0.45 fs, at design time
};
// Fits the allpass cascade so partials 2..10 (below 0.45 fs) follow partial_ratio(k, b) for a string
// whose first partial is f1_hz. Takes the fewest stages whose worst error is below 1 cent, else the
// best of them (identical first-order sections: 10 are enough for 2 cents up to about key 70).
Dispersion design_dispersion(double f1_hz, double b, double rate);

struct Loss {
    double g = 0.999;
    double a1 = -0.01;
};
// One-pole loss filter for a loop with phase delay d1 at the fundamental (w1) and d2 at w2: decays
// by 60 dB in t60_1 at the fundamental and in t60_2 at w2 (t60_2 <= t60_1).
Loss design_loss(double w1, double d1, double t60_1, double w2, double d2, double t60_2, double rate);

struct StringCoefs {
    int delay = 2;     // N, integer delay line length
    double thiran = 0; // Thiran allpass coefficient
    int stages = 0;
    double a = 0.0;    // dispersion allpass coefficient
    Loss loss;         // ringing
    Loss damper;       // after note-off
    double gain = 1.0; // excitation share of this loop
};
// The complete loop of one string with first partial f1_hz. `t60_s` at the fundamental,
// `hf_ratio` = T60 at 4 kHz / T60 at the fundamental (BRIGHT), `damper_s` after note-off.
StringCoefs design_string(double f1_hz, const Dispersion& disp, double t60_s, double hf_ratio, double damper_s,
                          double rate);

// Frequency of partial k of a designed loop, in Hz (solves w·D(w) = 2πk). For tests and tools.
double loop_partial_hz(const StringCoefs& s, int k, double rate);
// T60 in seconds of the loop at frequency hz (ringing or damper loss).
double loop_t60_s(const StringCoefs& s, double hz, double rate, bool damped);

} // namespace phos::dsp::piano
