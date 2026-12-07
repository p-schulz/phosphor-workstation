#include "engine/piano_tables.h"

#include <algorithm>
#include <cmath>

namespace phos::engine {

namespace piano = dsp::piano;

namespace {

// Per loop: detune in units of UNISON cents, T60 factor, excitation gain (fast, slow, fast).
constexpr std::array<double, piano::kMaxLoops> kDetune = {-0.5, 0.5, 0.1};
constexpr std::array<double, piano::kMaxLoops> kT60 = {0.45, 1.5, 0.45};
constexpr std::array<double, piano::kMaxLoops> kGain = {1.0, 0.3, 0.8};

} // namespace

double piano_target_hz(int note, const model::PianoParams& p) {
    const double cents = p.stretch ? piano::stretch_cents(note, p.inharm) : 0.0;
    return 440.0 * std::exp2((note - 69) / 12.0 + cents / 1200.0);
}

std::shared_ptr<const PianoTables> build_piano_tables(const model::PianoParams& p, std::uint32_t rate,
                                                      std::shared_ptr<const PianoDispersion>& dispersion) {
    const double fs = rate;
    if (!dispersion || dispersion->rate != rate || dispersion->inharm != p.inharm || dispersion->stretch != p.stretch) {
        auto d = std::make_shared<PianoDispersion>();
        d->rate = rate;
        d->inharm = p.inharm;
        d->stretch = p.stretch;
        for (int n = piano::kLowKey; n <= piano::kHighKey; ++n) {
            d->keys[static_cast<std::size_t>(n)] =
                piano::design_dispersion(piano_target_hz(n, p), p.inharm * piano::inharmonicity(n), fs);
        }
        dispersion = std::move(d);
    }
    auto t = std::make_shared<PianoTables>();
    // T60 at 4 kHz relative to the fundamental: BRIGHT 0 dull felt-and-wood, 1 a bright modern grand.
    const double hf_ratio = 0.04 + 0.3 * static_cast<double>(p.bright);
    for (int n = piano::kLowKey; n <= piano::kHighKey; ++n) {
        PianoKey& k = t->keys[static_cast<std::size_t>(n)];
        const int strings = piano::unison_strings(n);
        k.loops = std::max(2, strings);
        k.damper = n < 89;
        k.f1_hz = piano_target_hz(n, p);
        k.period = fs / k.f1_hz;
        const double t60 = piano::base_t60_s(n) * static_cast<double>(p.decay);
        double fast_gain = 0.0;
        for (int i = 0; i < k.loops; ++i) {
            const auto ii = static_cast<std::size_t>(i);
            const double spread = i < strings ? kDetune[ii] : 0.05; // polarisation loop of a single string
            const double f1 = k.f1_hz * std::exp2(spread * static_cast<double>(p.unison_cents) / 1200.0);
            k.s[ii] = piano::design_string(f1, dispersion->keys[static_cast<std::size_t>(n)], t60 * kT60[ii], hf_ratio,
                                           0.001 * static_cast<double>(p.damper_ms), fs);
            k.s[ii].gain = kGain[ii];
            fast_gain += kT60[ii] < 1.0 ? kGain[ii] : 0.0;
        }
        for (int i = 0; i < k.loops; ++i) { // the same loudness whatever the string count
            k.s[static_cast<std::size_t>(i)].gain /= fast_gain;
        }
    }
    return t;
}

} // namespace phos::engine
