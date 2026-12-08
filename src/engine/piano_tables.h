#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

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

// The commuted excitation (M12 K4): for 16 key groups × 8 velocity layers, the force of a felt
// hammer on the string (dsp::piano::hammer_force), voiced so the group's loudest layer has unit
// magnitude at the group's fundamental, mixed by BODY with its convolution by the generated soundboard response. Voices
// read the two layers around their velocity and crossfade; they hold a pointer, so the engine keeps an excitation alive
// while a voice reads it (VoicePool::all_resources).
struct PianoExcitation {
    static constexpr int kGroups = 16;
    static constexpr int kLayers = 8;
    std::uint32_t rate = 0;
    float hardness = -1.0f;
    float body = -1.0f;
    std::size_t length = 0;  // frames per table
    std::vector<float> data; // table (group, layer) at (group * kLayers + layer) * length
    const float* table(int group, int layer) const {
        return data.data() + static_cast<std::size_t>(group * kLayers + layer) * length;
    }
    static int group_of(int note);      // A0..C8 -> 0..15
    static int group_center(int group); // the key the group's hammer is simulated for
};

std::shared_ptr<const PianoExcitation> build_piano_excitation(float hardness, float body, std::uint32_t rate);

struct PianoKey {
    int loops = 0; // 0: no string (outside A0..C8)
    int group = 0; // excitation key group
    std::array<dsp::piano::StringCoefs, dsp::piano::kMaxLoops> s{};
    bool damper = true;  // keys 89 (F6) and up ring on, as on a real piano
    double period = 0.0; // samples per cycle of the key's fundamental
    double f1_hz = 0.0;  // the key's target fundamental (with stretch)
    // The key's strings as the resonance stage hears them (M12 K6): one harmonic loop at f1_hz (no
    // dispersion, so its partials sit near the other keys' harmonics), ringing like the key's slow loop.
    dsp::piano::StringCoefs sympathetic{};
};

struct PianoTables {
    std::array<PianoKey, 128> keys{};
    std::shared_ptr<const PianoExcitation> excitation;
};

// The part of PianoParams the tables depend on (the voices read the rest live).
struct PianoTableKey {
    std::uint32_t rate = 0;
    float unison_cents = 0.0f;
    float inharm = 0.0f;
    bool stretch = false;
    float decay = 0.0f;
    float damper_ms = 0.0f;
    float bright = 0.0f;
    float hardness = 0.0f;
    float body = 0.0f;
    friend bool operator==(const PianoTableKey&, const PianoTableKey&) = default;
    static PianoTableKey of(const model::PianoParams& p, std::uint32_t rate) {
        return {rate, p.unison_cents, p.inharm, p.stretch, p.decay, p.damper_ms, p.bright, p.hardness, p.body};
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

// The slow parts, reused between builds while their inputs stay: dispersion fits (rate, INHARM,
// STRETCH; ~0.1 s) and excitation tables (rate, HARDNESS, BODY; ~0.3 s).
struct PianoCache {
    std::shared_ptr<const PianoDispersion> dispersion;
    std::shared_ptr<const PianoExcitation> excitation;
};

// Worker thread (allocates; may take a few tenths of a second). `cache` is read and updated.
std::shared_ptr<const PianoTables> build_piano_tables(const model::PianoParams& p, std::uint32_t rate,
                                                      PianoCache& cache);

// Fundamental the PIANO model aims at for `note`: equal temperament (A4 = 440 Hz) plus the
// stretch when STRETCH is on.
double piano_target_hz(int note, const model::PianoParams& p);

} // namespace phos::engine
