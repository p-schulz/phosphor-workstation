#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

#include <span>
#include <vector>

#include "engine/drum_voice.h"
#include "engine/epiano_voice.h"
#include "engine/gb_voice.h"
#include "engine/messages.h"
#include "engine/piano_resonance.h"
#include "engine/piano_voice.h"
#include "engine/sampler_voice.h"
#include "engine/snes_voice.h"
#include "engine/synth_voice.h"
#include "engine/wave_voice.h"

namespace phos::engine {

// Fixed voice pool: one tagged slot per voice for every instrument kind (SAMPLER, WAVETABLE, SYNTH,
// DRUM) plus the M1 test voices (sine, click). No allocation after construction.
// Steal order (PLAN.md §6.5): released-oldest -> quietest -> oldest, first within the instrument's own
// polyphony limit, then in the whole pool. A PIANO key that still sounds is struck again in its voice.
class VoicePool {
public:
    static constexpr int kMaxVoices = 64;
    static constexpr int kResonanceStages = 4; // PIANO instruments with sympathetic strings at once (K6)

    // Allocates the PIANO delay lines (kMaxVoices × PianoVoice::kMemoryFrames floats, 6 MB) and the
    // resonance stages' strings (kResonanceStages × 0.5 MB) once.
    VoicePool();
    VoicePool(const VoicePool&) = delete;
    VoicePool& operator=(const VoicePool&) = delete;

    void prepare(float sample_rate) noexcept;
    void set_limit(int voices) noexcept;
    void set_envelope(float attack_ms, float release_ms) noexcept;

    // `bus`: track 0..15, or kDirectBus (metronome, audition).
    void note_on(TestWave wave, int note, float velocity, int bus = 0) noexcept;
    void note_on_sampler(int slot, const SamplerBlock& block, int note, float velocity, int bus = 0) noexcept;
    // Any instrument kind. `blocks` gives the other instruments too (drum pads that play a sample).
    void note_on_instrument(int slot, std::span<const SamplerBlock> blocks, int note, float velocity, int bus) noexcept;
    // Releases the sampler voices of one instrument slot (audition stop).
    void release_slot(int slot) noexcept;
    // Releases voices playing `note` (on `bus` only, if >= 0). Live notes honour the sustain pedal,
    // sequencer note-offs do not.
    void note_off(int note, int bus = -1, bool honour_sustain = true) noexcept;
    // Sustain pedal (CC64): while down, note-offs are deferred until the pedal goes up. The live
    // pedal holds every voice; a sequencer pedal (a CC 64 lane) holds the voices of its track's bus,
    // sequencer note-offs included.
    void set_sustain(bool down) noexcept;
    void set_sustain_bus(int bus, bool down) noexcept;
    bool pedal_down(int bus) const noexcept { return sustain_ || (bus >= 0 && (pedal_buses_ >> bus & 1u) != 0); }
    // Pitch multiplier for all sine voices (pitch bend), and mod-wheel vibrato depth 0..1
    // (5.5 Hz, up to +-50 cents).
    void set_pitch_ratio(double ratio) noexcept { pitch_ratio_ = ratio; }
    void set_vibrato(float depth) noexcept { vibrato_depth_ = depth; }
    void release_all() noexcept;
    void kill_all() noexcept;

    // Adds each voice into its bus (lefts[bus], rights[bus], kBusCount entries). Sampler voices
    // read their live parameters from `blocks`.
    void render(std::span<float* const> lefts, std::span<float* const> rights, std::size_t frames,
                std::span<const SamplerBlock> blocks, double bpm = 120.0) noexcept;
    // Everything into one stereo buffer (tests).
    void render(float* left, float* right, std::size_t frames, std::span<const SamplerBlock> blocks = {}) noexcept;
    // SNES voices at 32 kHz into the SNES bus scratch (dry and echo send), sample by sample so that
    // pitch modulation can read the previous voice. `track_gain` / `track_pan`: per bus.
    void render_snes(float* dry_l, float* dry_r, float* wet_l, float* wet_r, std::size_t frames,
                     std::span<const SamplerBlock> blocks, const std::int16_t* noise,
                     std::span<const float> track_gain, std::span<const float> track_pan) noexcept;
    // STRICT modes (PLAN.md §7.4): CMI 16 wavetable voices, GB 4 channels, SNES 8 voices.
    void set_strict(bool cmi, bool gb, bool snes) noexcept {
        strict_cmi_ = cmi;
        strict_gb_ = gb;
        strict_snes_ = snes;
    }
    int active_of(model::InstrumentKind kind) const noexcept;
    // Page D's playhead: 0..1 through the sound of the newest sounding WAVETABLE, SAMPLER or SNES
    // voice of instrument `slot`, or -1 when none plays.
    float position_of(int slot, std::span<const SamplerBlock> blocks) const noexcept;

    // Calls fn(const void*) with the sample data or wave tables every sounding voice reads; stops
    // when fn returns false (the engine keeps those alive until no voice uses them).
    template <typename Fn> bool all_resources(Fn&& fn) const noexcept {
        for (const Voice& v : voices_) {
            if (v.stage == Stage::Off) {
                continue;
            }
            const void* r = v.kind == Kind::Sampler ? static_cast<const void*>(v.sv.sample())
                            : v.kind == Kind::Wave  ? static_cast<const void*>(v.wv.tables())
                            : v.kind == Kind::Snes  ? static_cast<const void*>(v.snes.brr())
                            : v.kind == Kind::Piano ? v.pv.resource()
                                                    : nullptr;
            if (r && !fn(r)) {
                return false;
            }
        }
        return true;
    }

    int active() const noexcept;
    // Voices instrument `slot` holds, and whether one of them plays `note` (not yet released).
    int active_in(int slot) const noexcept {
        int n = 0;
        for (const Voice& v : voices_) {
            n += v.stage != Stage::Off && v.kind != Kind::Test && v.slot == slot ? 1 : 0;
        }
        return n;
    }
    bool holds(int slot, int note) const noexcept {
        for (const Voice& v : voices_) {
            if ((v.stage == Stage::Attack || v.stage == Stage::Sustain) && v.kind != Kind::Test && v.slot == slot &&
                v.note == note) {
                return true;
            }
        }
        return false;
    }
    // Resonance stages in use (tests).
    int resonating() const noexcept {
        int n = 0;
        for (const PianoResonance& r : resonance_) {
            n += r.slot() >= 0 ? 1 : 0;
        }
        return n;
    }
    int limit() const noexcept { return limit_; }
    std::uint64_t steals() const noexcept { return steals_; }

    static double note_hz(int note) noexcept; // A4 (69) = 440 Hz

private:
    enum class Stage : std::uint8_t { Off, Attack, Sustain, Release };
    enum class Kind : std::uint8_t { Test, Sampler, Wave, Synth, Drum, Gb, Snes, Epiano, Piano };
    struct Voice {
        Stage stage = Stage::Off;
        TestWave wave = TestWave::Sine;
        int note = 0;
        std::uint64_t order = 0; // start order, smaller = older
        double phase = 0.0;
        double phase_inc = 0.0;
        float velocity = 0.0f;
        float env = 0.0f;
        std::uint32_t age = 0; // frames since start (click length)
        bool sustained = false; // note-off arrived while the pedal was down
        Kind kind = Kind::Test;
        std::uint8_t bus = 0;
        int slot = 0; // instrument slot (wave, synth, drum)
        SamplerVoice sv;
        WaveVoice wv;
        SynthVoice syn;
        DrumVoice dv;
        GbVoice gb;
        SnesVoice snes;
        EpianoVoice ep;
        PianoVoice pv;
        int gb_channel = -1; // STRICT GB: hardware channel 0..3
        std::uint64_t born = 0; // pool clock at note-on (frames)
    };

    int pick_slot() noexcept;
    // Per-instrument polyphony: when instrument `slot` already holds `max` voices, the one of them to
    // take over (released-oldest -> quietest -> oldest, as pick_slot), else nullptr.
    Voice* steal_in_slot(int slot, int max) noexcept;
    void render_voice(Voice& v, float* left, float* right, std::size_t frames, double pitch) noexcept;
    void release(Voice& v) noexcept;
    float level(const Voice& v) const noexcept {
        switch (v.kind) {
        case Kind::Sampler:
            return v.sv.level();
        case Kind::Wave:
            return v.wv.level();
        case Kind::Synth:
            return v.syn.level();
        case Kind::Drum:
            return v.dv.level();
        case Kind::Gb:
            return v.gb.level();
        case Kind::Snes:
            return v.snes.level();
        case Kind::Epiano:
            return v.ep.level();
        case Kind::Piano:
            return v.pv.level();
        case Kind::Test:
            break;
        }
        return v.env * v.velocity;
    }
    // The level stealing compares: a voice in its first 50 ms counts at least its velocity, so a note
    // still in its attack is not taken for the quietest (a fast run would otherwise steal each new
    // note's predecessor).
    float steal_level(const Voice& v) const noexcept {
        const float lv = level(v);
        return clock_ - v.born < static_cast<std::uint64_t>(0.05f * sample_rate_) ? std::max(lv, v.velocity) : lv;
    }
    // PIANO resonance (voice_pool_resonance.cpp), per render chunk: bind stages to the PIANO
    // instruments that sound and clear their inputs; after the voices, run them into their buses.
    void begin_resonance(std::span<const SamplerBlock> blocks) noexcept;
    void end_resonance(std::span<float* const> lefts, std::span<float* const> rights, std::size_t pos, std::size_t n,
                       std::span<const SamplerBlock> blocks) noexcept;
    void render_piano(Voice& v, float* left, float* right, std::size_t n, const SamplerBlock& b) noexcept;
    void limit_kind(Kind kind, int max) noexcept;     // kill the oldest of `kind` until fewer than max
    // STRICT GB channel for a new note; `owner` is the voice still sounding on it (or null), which the
    // new note takes over.
    int gb_channel_for(model::GbChannel c, Voice*& owner) noexcept;
    Voice& start_voice(Kind kind, int slot, int note, float velocity, int bus) noexcept;
    Voice& init_voice(Voice& v, Kind kind, int slot, int note, float velocity, int bus) noexcept;

    std::array<Voice, kMaxVoices> voices_{};
    std::vector<float> piano_memory_; // PIANO delay lines, one block per voice
    std::vector<float> resonance_memory_;
    std::array<PianoResonance, kResonanceStages> resonance_{};
    std::array<std::array<float, 64>, kResonanceStages> resonance_in_{};
    std::array<std::array<std::uint64_t, 2>, kResonanceStages> resonance_sounding_{};
    std::array<std::int8_t, kInstrumentSlots> slot_stage_{}; // resonance stage of each instrument, or -1
    int limit_ = 32;
    float sample_rate_ = 48000.0f;
    float attack_step_ = 0.0f;
    float release_coef_ = 0.0f;
    std::uint64_t next_order_ = 1;
    std::uint64_t clock_ = 0; // frames rendered
    std::uint64_t steals_ = 0;
    bool sustain_ = false;
    std::uint32_t pedal_buses_ = 0; // sequencer pedals, one bit per bus
    double pitch_ratio_ = 1.0;
    float vibrato_depth_ = 0.0f;
    double lfo_phase_ = 0.0;
    std::array<int, kInstrumentSlots> last_note_{}; // per instrument, for glide
    std::uint32_t seed_ = 0x1234567u;
    int slot_limit_ = kMaxVoices; // polyphony of the instrument start_voice() is starting a note for
    bool strict_cmi_ = false;
    bool strict_gb_ = false;
    bool strict_snes_ = false;
};

} // namespace phos::engine
