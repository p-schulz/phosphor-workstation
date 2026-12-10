#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "dsp/piano_design.h"
#include "engine/piano_tables.h"

namespace phos::engine {

// The resonance stage of one PIANO instrument (PLAN.md §7.3, M12 K6): the strings of all 88 keys,
// each one harmonic waveguide loop (PianoKey::sympathetic), driven by the instrument's own sound at
// the bridge. A string sounds along when its partials meet the played notes' partials (the octave
// below, the fifth below the octave, ...), which is what makes the open-pedal sound of a grand.
//
// Undamped are the strings whose damper is lifted: every string while the pedal is down, and keys
// 89 and up (no dampers) always. Damped strings take no input and fall silent within DAMPER. A key
// that sounds in a voice of its own takes no input either: those strings are the voice.
//
// Each string's input is scaled by 1 − its loop gain at the fundamental, so a sine held at that
// frequency builds up to its own level (in about T60 / 7). RESONANCE sets the output level.
// Delay-line memory belongs to the VoicePool (attach()), sized for 192 kHz.
class PianoResonance {
public:
    static constexpr int kStrings = dsp::piano::kHighKey - dsp::piano::kLowKey + 1; // 88

    // Floats one stage needs (every key's delay line at 192 kHz).
    static std::size_t memory_frames() noexcept;
    void attach(float* memory) noexcept;
    void prepare(float rate) noexcept;

    // Takes the stage for instrument `slot` playing on `bus`; clears the loops (each line on the
    // first render: only the part the current tables use).
    void bind(int slot, int bus) noexcept;
    void unbind() noexcept { slot_ = -1; }
    int slot() const noexcept { return slot_; }
    int bus() const noexcept { return bus_; }
    void set_bus(int bus) noexcept { bus_ = bus; }

    // Adds n frames (n <= 64) to left/right. `in`: the instrument's mono sum. `sounding`: bit per
    // MIDI note with a voice of this instrument. `amount`: RESONANCE 0..1.
    void render(const float* in, float* left, float* right, std::size_t n, const PianoTables& tables, float amount,
                bool pedal, const std::array<std::uint64_t, 2>& sounding) noexcept;
    // Peak of the output, falling with a 100 ms time constant.
    float level() const noexcept { return level_; }

private:
    struct String {
        float* line = nullptr;
        int capacity = 0; // frames reserved in the memory block
        int pos = 0;
        double y1 = 0.0;    // loss filter
        double th_x1 = 0.0; // Thiran allpass
        double th_y1 = 0.0;
        double damp = 0.0; // 0 ringing .. 1 damped (the damper falls over 20 ms)
        int quiet = 0;     // frames in a row below -140 dB: a whole loop of them and a damped string rests
        float pan_l = 1.0f;
        float pan_r = 1.0f;
    };
    std::array<String, kStrings> strings_{};
    float rate_ = 48000.0f;
    int slot_ = -1;
    int bus_ = 0;
    float level_ = 0.0f;
    // DC blockers (20 Hz) on the input and the output: a loop's gain at DC is near 1 in the treble,
    // where the strings have no dampers, so DC (the key thump) would stay in them forever.
    float dc_coef_ = 0.997f;
    std::array<float, 2> in_dc_{};  // x1, y1
    std::array<float, 4> out_dc_{}; // left x1, y1, right x1, y1
    bool fresh_ = false;            // bound since the last render: clear the lines
};

} // namespace phos::engine
