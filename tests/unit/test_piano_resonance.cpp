// M12 K6: the PIANO resonance stage (sympathetic strings) and the sequencer's sustain pedal
// (PLAN.md §7.3).

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "core/rt_guard.h"
#include "engine/messages.h"
#include "engine/piano_resonance.h"
#include "engine/piano_tables.h"
#include "engine/voice_pool.h"

using namespace phos;

namespace {

constexpr float kRate = 48000.0f;

engine::SamplerBlock block_of(const model::Instrument& inst) {
    engine::SamplerBlock b = engine::sampler_block(nullptr, inst.sampler);
    b.kind = inst.kind;
    b.synth = inst.synth;
    b.piano = inst.piano;
    return b;
}

std::shared_ptr<const engine::PianoTables> piano_tables() {
    static engine::PianoCache cache;
    static const auto t = engine::build_piano_tables(model::PianoParams{}, static_cast<std::uint32_t>(kRate), cache);
    return t;
}

double rms(const std::vector<float>& x, std::size_t from, std::size_t to) {
    double e = 0.0;
    for (std::size_t i = from; i < to; ++i) {
        e += static_cast<double>(x[i]) * x[i];
    }
    return std::sqrt(e / static_cast<double>(to - from));
}

double db(double ratio) { return 20.0 * std::log10(std::max(ratio, 1e-12)); }

std::size_t at(double seconds) { return static_cast<std::size_t>(seconds * kRate); }

// One PIANO on bus 0 played through a pool: key `note` struck at 0, let go at 0.3 s, `seconds` long.
std::vector<float> play(float resonance, bool pedal, int note, double seconds) {
    auto piano = model::make_instrument(model::InstrumentKind::Piano, "P");
    piano.piano.resonance = resonance;
    std::vector<engine::SamplerBlock> blocks = {block_of(piano)};
    blocks[0].piano_tables = piano_tables().get();
    engine::VoicePool pool;
    pool.prepare(kRate);
    pool.set_sustain_bus(0, pedal);
    pool.note_on_instrument(0, blocks, note, 0.8f, 0);
    std::vector<float> out;
    std::vector<float> l(32);
    std::vector<float> r(32);
    for (std::size_t pos = 0; pos < at(seconds); pos += 32) {
        if (pos == at(0.3) / 32 * 32) {
            pool.note_off(note, 0, false);
        }
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        pool.render(l.data(), r.data(), 32, blocks);
        out.insert(out.end(), l.begin(), l.end());
    }
    return out;
}

// The stage alone, driven by a sine of `hz` for `seconds` (pedal down), then `after` seconds with
// the pedal as given. Returns the left output.
std::vector<float> drive(double hz, double seconds, bool pedal_after = true, double after = 0.0) {
    engine::PianoResonance stage;
    std::vector<float> memory(engine::PianoResonance::memory_frames());
    stage.attach(memory.data());
    stage.prepare(kRate);
    stage.bind(0, 0);
    const auto& t = *piano_tables();
    std::vector<float> out;
    std::array<float, 32> in{};
    std::array<float, 32> l{};
    std::array<float, 32> r{};
    double phase = 0.0;
    const std::array<std::uint64_t, 2> none{};
    for (std::size_t pos = 0; pos < at(seconds + after); pos += 32) {
        const bool driving = pos < at(seconds);
        for (auto& x : in) {
            x = driving ? static_cast<float>(0.1 * std::sin(phase)) : 0.0f;
            phase += 2.0 * std::numbers::pi * hz / kRate;
        }
        l.fill(0.0f);
        r.fill(0.0f);
        stage.render(in.data(), l.data(), r.data(), 32, t, 1.0f, driving || pedal_after, none);
        out.insert(out.end(), l.begin(), l.end());
    }
    return out;
}

} // namespace

TEST_CASE("resonance: the open pedal makes other strings sound along, closed dampers do not", "[piano][resonance]") {
    const auto dry = play(0.0f, true, 60, 1.5);
    const auto wet = play(0.6f, true, 60, 1.5);
    const auto dry_up = play(0.0f, false, 60, 1.5);
    const auto wet_up = play(0.6f, false, 60, 1.5);
    std::vector<float> diff(dry.size());
    std::vector<float> diff_up(dry.size());
    for (std::size_t i = 0; i < dry.size(); ++i) {
        diff[i] = wet[i] - dry[i];
        diff_up[i] = wet_up[i] - dry_up[i];
    }
    const double note = rms(dry, at(0.1), at(0.3));
    const double open = rms(diff, at(0.5), at(1.5));
    const double closed = rms(diff_up, at(0.5), at(1.5));
    INFO("note " << db(note) << " dB, resonance with pedal " << db(open) << " dB, without " << db(closed) << " dB");
    CHECK(db(open / note) > -36.0);   // audible under the held note
    CHECK(db(open / note) < -6.0);    // and well below it
    CHECK(db(closed / open) < -20.0); // the dampers stop all but the top strings
}

TEST_CASE("resonance: strings answer their own frequencies, not those between them", "[piano][resonance]") {
    const double f1 = piano_tables()->keys[57].f1_hz; // A3
    const auto tuned = drive(f1, 2.0);
    const auto between = drive(f1 * std::exp2(0.5 / 12.0), 2.0); // a quarter tone higher
    const double on = rms(tuned, at(1.8), at(2.0));
    const double off = rms(between, at(1.8), at(2.0));
    INFO("tuned " << db(on) << " dB, between " << db(off) << " dB");
    CHECK(db(on / off) > 12.0);
    CHECK(on > 0.01); // input 0.1: the strings build up to a level of the same order
}

TEST_CASE("resonance: the dampers stop the strings when the pedal goes up", "[piano][resonance]") {
    // DAMPER 250 ms is the 60 dB time: 40 dB within 2/3 of it (+20 %), plus the 20 ms fall.
    const auto out = drive(piano_tables()->keys[57].f1_hz, 1.0, false, 0.5);
    const double ringing = rms(out, at(0.9), at(1.0));
    const double later = rms(out, at(1.0 + 0.2 + 0.03), at(1.0 + 0.25 + 0.03));
    INFO("ringing " << db(ringing) << " dB, after the damper " << db(later) << " dB");
    CHECK(db(later / ringing) < -40.0);
    const auto held = drive(piano_tables()->keys[57].f1_hz, 1.0, true, 0.5);
    CHECK(db(rms(held, at(1.23), at(1.28)) / ringing) > -6.0); // pedal still down: rings on
}

TEST_CASE("resonance: a stage is taken while the piano sounds and given back after", "[piano][resonance]") {
    auto piano = model::make_instrument(model::InstrumentKind::Piano, "P");
    auto dull = piano;
    dull.piano.resonance = 0.0f;
    std::vector<engine::SamplerBlock> blocks = {block_of(piano), block_of(dull)};
    blocks[0].piano_tables = piano_tables().get();
    blocks[1].piano_tables = piano_tables().get();
    engine::VoicePool pool;
    pool.prepare(kRate);
    std::vector<float> l(256);
    std::vector<float> r(256);
    pool.note_on_instrument(1, blocks, 60, 0.8f, 1);
    pool.render(l.data(), r.data(), 256, blocks);
    CHECK(pool.resonating() == 0); // RESONANCE 0: none
    pool.note_on_instrument(0, blocks, 64, 0.8f, 0);
    pool.render(l.data(), r.data(), 256, blocks);
    CHECK(pool.resonating() == 1);
    pool.note_off(64, -1, false);
    pool.note_off(60, -1, false);
    for (int i = 0; i < 2000 && (pool.active() > 0 || pool.resonating() > 0); ++i) {
        pool.render(l.data(), r.data(), 256, blocks);
    }
    std::fill(l.begin(), l.end(), 0.0f);
    pool.render(l.data(), r.data(), 256, blocks);
    INFO("tail " << db(rms(l, 0, 256)) << " dB");
    INFO("active " << pool.active() << " in 0: " << pool.active_in(0) << " in 1: " << pool.active_in(1));
    CHECK(pool.active() == 0);
    CHECK(pool.resonating() == 0);
}

TEST_CASE("sustain pedal: a sequencer pedal holds its own track's notes", "[piano][engine]") {
    auto synth = model::make_instrument(model::InstrumentKind::Synth, "S");
    std::vector<engine::SamplerBlock> blocks = {block_of(synth)};
    engine::VoicePool pool;
    pool.prepare(kRate);
    pool.note_on_instrument(0, blocks, 60, 0.8f, 0);
    pool.note_on_instrument(0, blocks, 62, 0.8f, 1);
    pool.set_sustain_bus(0, true);
    pool.note_off(60, 0, false);
    pool.note_off(62, 1, false);
    CHECK(pool.holds(0, 60));
    CHECK_FALSE(pool.holds(0, 62));
    pool.set_sustain(false); // the live pedal going up leaves the track's pedal alone
    CHECK(pool.holds(0, 60));
    pool.set_sustain_bus(0, false);
    CHECK_FALSE(pool.holds(0, 60));
}

TEST_CASE("resonance is allocation-free", "[piano][resonance][realtime]") {
    auto piano = model::make_instrument(model::InstrumentKind::Piano, "P");
    piano.piano.resonance = 1.0f;
    std::vector<engine::SamplerBlock> blocks = {block_of(piano), block_of(piano)};
    blocks[0].piano_tables = piano_tables().get();
    blocks[1].piano_tables = piano_tables().get();
    engine::VoicePool pool;
    pool.prepare(kRate);
    std::vector<float> l(256);
    std::vector<float> r(256);
    const bool guard = rt::guard_enabled();
    if (guard) {
        rt::set_abort_on_violation(false);
    }
    const auto before = rt::violations();
    {
        rt::Scope realtime;
        for (int i = 0; i < 300; ++i) {
            pool.set_sustain_bus(i % 2, (i / 20) % 2 == 0);
            pool.note_on_instrument(i % 2, blocks, 36 + (i * 7) % 60, 0.6f, i % 2);
            pool.note_off(36 + (i * 5) % 60, -1, false);
            if (i == 150) {
                pool.kill_all();
            }
            pool.render(l.data(), r.data(), 256, blocks);
        }
    }
    CHECK(rt::violations() == before);
    if (guard) {
        rt::set_abort_on_violation(true);
    }
}
