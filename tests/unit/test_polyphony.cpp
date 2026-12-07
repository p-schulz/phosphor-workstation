// M12 K5: per-instrument polyphony and PIANO restrike (PLAN.md §6.5, §7.3).

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "core/rt_guard.h"
#include "engine/messages.h"
#include "engine/piano_tables.h"
#include "engine/voice_pool.h"
#include "model/wavetable.h"

using namespace phos;
using Catch::Approx;

namespace {

constexpr float kRate = 48000.0f;

engine::SamplerBlock block_of(const model::Instrument& inst) {
    engine::SamplerBlock b = engine::sampler_block(nullptr, inst.sampler);
    b.kind = inst.kind;
    b.synth = inst.synth;
    b.epiano = inst.epiano;
    b.piano = inst.piano;
    return b;
}

struct Rig {
    std::vector<engine::SamplerBlock> blocks;
    engine::VoicePool pool;
    std::vector<float> l = std::vector<float>(512);
    std::vector<float> r = std::vector<float>(512);
    Rig() {
        pool.prepare(kRate);
        pool.set_limit(engine::VoicePool::kMaxVoices);
    }
    void on(int slot, int note, float vel = 0.8f) { pool.note_on_instrument(slot, blocks, note, vel, slot); }
    // `frames` of output (left channel), in 32-frame steps.
    std::vector<float> run(std::size_t frames) {
        std::vector<float> out;
        for (std::size_t pos = 0; pos < frames; pos += 32) {
            std::fill(l.begin(), l.end(), 0.0f);
            std::fill(r.begin(), r.end(), 0.0f);
            pool.render(l.data(), r.data(), 32, blocks);
            out.insert(out.end(), l.begin(), l.begin() + 32);
        }
        return out;
    }
};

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

} // namespace

TEST_CASE("polyphony: an instrument steals its own voices, others keep theirs", "[polyphony][engine]") {
    Rig rig;
    auto synth = model::make_instrument(model::InstrumentKind::Synth, "S");
    synth.sampler.polyphony = 4;
    rig.blocks = {block_of(synth), block_of(model::make_instrument(model::InstrumentKind::Synth, "T"))};
    for (int n = 0; n < 4; ++n) {
        rig.on(1, 40 + n); // the other instrument: default 32
    }
    for (int n = 0; n < 7; ++n) {
        rig.on(0, 60 + n);
        rig.run(64);
    }
    CHECK(rig.pool.active_in(0) == 4);
    CHECK(rig.pool.active_in(1) == 4);
    for (int n = 0; n < 3; ++n) {
        CHECK_FALSE(rig.pool.holds(0, 60 + n)); // all held at the same level: the oldest went
    }
    for (int n = 3; n < 7; ++n) {
        CHECK(rig.pool.holds(0, 60 + n));
    }
    CHECK(rig.pool.steals() == 3);
}

TEST_CASE("polyphony: steal order within an instrument is released, quietest, oldest", "[polyphony][engine]") {
    Rig rig;
    auto synth = model::make_instrument(model::InstrumentKind::Synth, "S");
    synth.sampler.polyphony = 3;
    synth.sampler.amp = model::Adsr{1.0f, 10.0f, 1.0f, 2000.0f}; // long release: released voices still sound
    synth.sampler.vel_to_amp = 1.0f;
    rig.blocks = {block_of(synth)};
    rig.on(0, 60, 1.0f);
    rig.on(0, 62, 1.0f);
    rig.on(0, 64, 1.0f);
    rig.run(480);
    rig.pool.note_off(64, -1, false); // the newest, but released
    rig.run(480);
    rig.on(0, 65, 1.0f);
    CHECK(rig.pool.holds(0, 60));
    CHECK(rig.pool.holds(0, 62));
    CHECK(rig.pool.active_in(0) == 3); // 64's voice became 65

    rig.on(0, 67, 0.1f); // none released, all equally loud: 67 takes the oldest (60)
    CHECK_FALSE(rig.pool.holds(0, 60));
    rig.run(480);
    rig.on(0, 69, 1.0f); // now 67 is the quietest, though it is the newest
    CHECK_FALSE(rig.pool.holds(0, 67));
    CHECK(rig.pool.holds(0, 62));
    CHECK(rig.pool.holds(0, 65));
    rig.run(4800);
    rig.on(0, 71, 1.0f); // all equally loud again: the oldest (62)
    CHECK_FALSE(rig.pool.holds(0, 62));
    CHECK(rig.pool.holds(0, 65));
    CHECK(rig.pool.holds(0, 69));
    CHECK(rig.pool.active_in(0) == 3);
}

TEST_CASE("PIANO: a sounding key is struck again in its own voice", "[polyphony][piano]") {
    Rig rig;
    auto piano = model::make_instrument(model::InstrumentKind::Piano, "P");
    piano.piano.key_noise = 0.0f;
    const auto t = piano_tables();
    rig.blocks = {block_of(piano)};
    rig.blocks[0].piano_tables = t.get();

    rig.on(0, 60, 0.5f);
    const auto first = rig.run(24000);
    rig.on(0, 60, 0.5f);
    CHECK(rig.pool.active_in(0) == 1);
    const auto second = rig.run(24000);
    // The strings were still moving: no reset to zero, no click at the restrike.
    double typical = 0.0;
    for (std::size_t i = first.size() - 480; i < first.size(); ++i) {
        typical = std::max(typical, static_cast<double>(std::fabs(first[i] - first[i - 1])));
    }
    CHECK(std::fabs(second[0] - first.back()) < 4.0 * typical + 1e-3);
    // Struck again it is louder than just before.
    CHECK(rms(second, 0, 4800) > rms(first, first.size() - 4800, first.size()));

    // Released (damper falling), then struck again: the damper lifts and the key rings on.
    rig.pool.note_off(60, -1, false);
    rig.run(2400); // 50 ms into the damper
    rig.on(0, 60, 0.5f);
    CHECK(rig.pool.holds(0, 60));
    const auto after = rig.run(48000);
    CHECK(rms(after, 43200, 48000) > 0.05 * rms(after, 0, 4800)); // a damped key would be at -60 dB by now
    CHECK(rig.pool.active_in(0) == 1);

    // Other keys still take their own voices.
    rig.on(0, 64, 0.5f);
    rig.on(0, 67, 0.5f);
    CHECK(rig.pool.active_in(0) == 3);
}

TEST_CASE("polyphony and restrike are allocation-free", "[polyphony][realtime]") {
    Rig rig;
    auto piano = model::make_instrument(model::InstrumentKind::Piano, "P");
    piano.sampler.polyphony = 5;
    auto synth = model::make_instrument(model::InstrumentKind::Synth, "S");
    synth.sampler.polyphony = 2;
    const auto t = piano_tables();
    rig.blocks = {block_of(piano), block_of(synth)};
    rig.blocks[0].piano_tables = t.get();
    const bool guard = rt::guard_enabled();
    if (guard) {
        rt::set_abort_on_violation(false);
    }
    const auto before = rt::violations();
    {
        rt::Scope realtime;
        for (int i = 0; i < 200; ++i) {
            rig.on(0, 48 + (i * 5) % 12, 0.3f + 0.003f * static_cast<float>(i)); // restrikes and steals
            rig.on(1, 60 + i % 7);
            if (i % 3 == 0) {
                rig.pool.note_off(48 + (i * 7) % 12, -1, false);
            }
            std::fill(rig.l.begin(), rig.l.end(), 0.0f);
            rig.pool.render(rig.l.data(), rig.r.data(), 256, rig.blocks);
        }
    }
    CHECK(rt::violations() == before);
    if (guard) {
        rt::set_abort_on_violation(true);
    }
    CHECK(rig.pool.active_in(0) <= 5);
    CHECK(rig.pool.active_in(1) <= 2);
}
