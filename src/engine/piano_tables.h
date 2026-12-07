#pragma once

#include <array>
#include <cstdint>
#include <memory>

#include "dsp/piano_design.h"
#include "model/instrument.h"

namespace phos::engine {

// The string loops of every key of one PIANO instrument (PLAN.md §7.3, M12 K3), designed on the UI
// thread by the SnapshotBuilder and published with the snapshot. A voice copies its key at note-on.
//
// Each key has max(2, strings) loops. Loop 0 (and 2) decay fast and loud, loop 1 slow and quiet:
// the in-phase motion that drives the bridge and radiates quickly, and the motion that does not
// (Weinreich 1977, "Coupled piano strings"), so every note has the two-stage decay. Unison strings
// are detuned by UNISON cents around the key's pitch; a single bass string gets a second loop for its
// other polarisation, 0.05 × UNISON apart.
struct PianoKey {
    int loops = 0; // 0: no string (outside A0..C8)
    std::array<dsp::piano::StringCoefs, dsp::piano::kMaxLoops> s{};
    bool damper = true;  // keys 89 (F6) and up ring on, as on a real piano
    double period = 0.0; // samples per cycle of the key's fundamental
    double f1_hz = 0.0;  // the key's target fundamental (with stretch)
};

struct PianoTables {
    std::array<PianoKey, 128> keys{};
};

// The part of PianoParams the tables depend on (the excitation reads the rest live).
struct PianoTableKey {
    std::uint32_t rate = 0;
    float unison_cents = 0.0f;
    float inharm = 0.0f;
    bool stretch = false;
    float decay = 0.0f;
    float damper_ms = 0.0f;
    float bright = 0.0f;
    friend bool operator==(const PianoTableKey&, const PianoTableKey&) = default;
    static PianoTableKey of(const model::PianoParams& p, std::uint32_t rate) {
        return {rate, p.unison_cents, p.inharm, p.stretch, p.decay, p.damper_ms, p.bright};
    }
};

// Dispersion fits per key depend only on rate, INHARM and STRETCH (the slow part, ~0.1 s for the
// keyboard); `previous` supplies them when those match.
struct PianoDispersion {
    std::uint32_t rate = 0;
    float inharm = -1.0f;
    bool stretch = false;
    std::array<dsp::piano::Dispersion, 128> keys{};
};

std::shared_ptr<const PianoTables> build_piano_tables(const model::PianoParams& p, std::uint32_t rate,
                                                      std::shared_ptr<const PianoDispersion>& dispersion);

// Fundamental the PIANO model aims at for `note`: equal temperament (A4 = 440 Hz) plus the
// stretch when STRETCH is on.
double piano_target_hz(int note, const model::PianoParams& p);

} // namespace phos::engine
