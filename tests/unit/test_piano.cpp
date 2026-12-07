// M12 K3: PIANO waveguide strings (PLAN.md §7.3, §9 M12 AC).

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <memory>
#include <vector>

#include "core/rt_guard.h"
#include "dsp/analysis.h"
#include "dsp/piano_design.h"
#include "dsp/piano_hammer.h"
#include "engine/engine.h"
#include "engine/piano_voice.h"
#include "engine/snapshot_builder.h"
#include "model/wavetable.h"

using namespace phos;
using Catch::Approx;
namespace piano = dsp::piano;

namespace {

constexpr double kRate = 48000.0;

double cents(double a, double b) { return 1200.0 * std::log2(a / b); }

// One cache for the whole file: the excitation (~0.3 s) is built once per HARDNESS / BODY.
std::shared_ptr<const engine::PianoTables> tables(const model::PianoParams& p) {
    static engine::PianoCache cache;
    return engine::build_piano_tables(p, static_cast<std::uint32_t>(kRate), cache);
}

// Mono render of one PIANO voice; note-off after `hold` frames.
std::vector<float> play(const model::PianoParams& pp, const engine::PianoTables& t, int note, float velocity,
                        std::size_t hold, std::size_t frames) {
    model::Instrument inst = model::make_instrument(model::InstrumentKind::Piano, "P");
    inst.piano = pp;
    std::vector<float> memory(engine::PianoVoice::kMemoryFrames);
    engine::PianoVoice v;
    v.attach(memory.data());
    v.start(inst.sampler, pp, t, note, velocity, static_cast<float>(kRate), 99u);
    std::vector<float> l(frames, 0.0f);
    std::vector<float> r(frames, 0.0f);
    for (std::size_t pos = 0; pos < frames; pos += 32) {
        if (pos == hold) {
            v.release();
        }
        v.render(l.data() + pos, r.data() + pos, std::min<std::size_t>(32, frames - pos), inst.sampler);
    }
    return l;
}

// Frequency of the strongest spectral peak within ±`span` cents of `near_hz`: Hann window, quadratic
// interpolation of the log magnitude (about 1 % of a bin).
double peak_hz(const std::vector<float>& x, std::size_t from, double near_hz, double span = 40.0) {
    constexpr std::size_t kN = 1u << 17;
    std::vector<std::complex<double>> buf(kN);
    for (std::size_t i = 0; i < kN; ++i) {
        const double w = 0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * static_cast<double>(i) / kN);
        buf[i] = from + i < x.size() ? w * x[from + i] : 0.0;
    }
    dsp::fft(buf);
    const double bin_hz = kRate / kN;
    const auto lo = static_cast<std::size_t>(near_hz * std::exp2(-span / 1200.0) / bin_hz);
    const auto hi = static_cast<std::size_t>(near_hz * std::exp2(span / 1200.0) / bin_hz) + 1;
    std::size_t best = lo;
    for (std::size_t k = lo; k <= hi; ++k) {
        best = std::abs(buf[k]) > std::abs(buf[best]) ? k : best;
    }
    const double a = std::log(std::abs(buf[best - 1]));
    const double b = std::log(std::abs(buf[best]));
    const double c = std::log(std::abs(buf[best + 1]));
    return (static_cast<double>(best) + 0.5 * (a - c) / (a - 2.0 * b + c)) * bin_hz;
}

// RMS in dB of consecutive windows of `ms`.
std::vector<double> rms_db(const std::vector<float>& x, double ms) {
    const auto w = static_cast<std::size_t>(ms * 0.001 * kRate);
    std::vector<double> out;
    for (std::size_t i = 0; i + w <= x.size(); i += w) {
        double s = 0.0;
        for (std::size_t j = i; j < i + w; ++j) {
            s += static_cast<double>(x[j]) * x[j];
        }
        out.push_back(10.0 * std::log10(std::max(s / static_cast<double>(w), 1e-30)));
    }
    return out;
}

// Least-squares slope in dB per second of env[from..to) (windows of `ms`).
double slope_db_s(const std::vector<double>& env, std::size_t from, std::size_t to, double ms) {
    double sx = 0, sy = 0, sxx = 0, sxy = 0;
    const double n = static_cast<double>(to - from);
    for (std::size_t i = from; i < to; ++i) {
        const double t = static_cast<double>(i) * ms * 0.001;
        sx += t;
        sy += env[i];
        sxx += t * t;
        sxy += t * env[i];
    }
    return (n * sxy - sx * sy) / (n * sxx - sx * sx);
}

} // namespace

TEST_CASE("stiff-string partials and stretched tuning follow their formulas", "[piano][dsp]") {
    CHECK(piano::partial_ratio(1, 4e-4) == Approx(1.0));
    CHECK(piano::partial_ratio(10, 4e-4) == Approx(10.0 * std::sqrt(1.04) / std::sqrt(1.0004)));
    CHECK(piano::inharmonicity(36) < piano::inharmonicity(69));
    CHECK(piano::inharmonicity(108) > 5e-3);
    CHECK(piano::stretch_cents(69, 1.0) == 0.0);
    for (int n = 22; n <= 108; ++n) {
        CHECK(piano::stretch_cents(n, 1.0) > piano::stretch_cents(n - 1, 1.0));
    }
    CHECK(piano::stretch_cents(21, 0.0) == 0.0);
    CHECK(piano::unison_strings(30) == 1);
    CHECK(piano::unison_strings(40) == 2);
    CHECK(piano::unison_strings(60) == 3);
}

TEST_CASE("designed loops: partials 1-10 of keys 36 and 69 within 2 cents, fundamentals within 1", "[piano][dsp]") {
    model::PianoParams p;
    p.unison_cents = 0.0f;
    const auto t = tables(p);
    for (const int note : {36, 69}) {
        const auto& key = t->keys[static_cast<std::size_t>(note)];
        const double b = piano::inharmonicity(note);
        for (int k = 1; k <= 10; ++k) {
            const double want = key.f1_hz * piano::partial_ratio(k, b);
            CHECK(std::fabs(cents(piano::loop_partial_hz(key.s[0], k, kRate), want)) < 2.0);
        }
    }
    for (const bool stretch : {false, true}) {
        p.stretch = stretch;
        p.unison_cents = 1.0f;
        const auto ts = tables(p);
        for (int n = piano::kLowKey; n <= piano::kHighKey; ++n) {
            const auto& key = ts->keys[static_cast<std::size_t>(n)];
            CHECK(std::fabs(cents(key.f1_hz, engine::piano_target_hz(n, p))) < 1e-9);
            // Each loop sits at its unison offset; their mean is the key's pitch.
            double mean = 0.0;
            for (int i = 0; i < key.loops; ++i) {
                mean += cents(piano::loop_partial_hz(key.s[static_cast<std::size_t>(i)], 1, kRate), key.f1_hz);
            }
            CHECK(std::fabs(mean / key.loops) < 1.0);
        }
    }
}

TEST_CASE("rendered PIANO notes sound at the designed partials", "[piano][engine]") {
    model::PianoParams p;
    p.unison_cents = 0.0f;
    p.stretch = false;
    const auto t = tables(p);
    for (const int note : {36, 69}) {
        const auto x = play(p, *t, note, 0.8f, 1u << 30, (1u << 17) + 4800);
        const double f1 = t->keys[static_cast<std::size_t>(note)].f1_hz;
        CHECK(std::fabs(cents(f1, 440.0 * std::exp2((note - 69) / 12.0))) < 1e-9);
        const double b = piano::inharmonicity(note);
        for (int k = 1; k <= 10; ++k) {
            if (k == 8) {
                continue; // the strike point at 1/8 of the string all but removes partial 8
            }
            const double want = f1 * piano::partial_ratio(k, b);
            CHECK(std::fabs(cents(peak_hz(x, 4800, want), want)) < 2.0);
        }
    }
}

TEST_CASE("PIANO loss filters decay by their T60 and the dampers by DAMPER", "[piano][dsp]") {
    model::PianoParams p;
    const auto t = tables(p);
    for (const int note : {33, 60, 84}) {
        const auto& key = t->keys[static_cast<std::size_t>(note)];
        const double t60 = piano::base_t60_s(note);
        CHECK(piano::loop_t60_s(key.s[0], key.f1_hz, kRate, false) == Approx(0.45 * t60).epsilon(0.05));
        CHECK(piano::loop_t60_s(key.s[1], key.f1_hz, kRate, false) == Approx(1.5 * t60).epsilon(0.05));
        CHECK(piano::loop_t60_s(key.s[0], key.f1_hz, kRate, true) == Approx(0.25).epsilon(0.05));
    }
}

TEST_CASE("PIANO notes show the two-stage decay", "[piano][engine]") {
    model::PianoParams p;
    const auto t = tables(p);
    for (const int note : {40, 60}) {
        const auto x = play(p, *t, note, 0.8f, 1u << 30, static_cast<std::size_t>(8.0 * kRate));
        const auto env = rms_db(x, 50.0);
        const double early = -slope_db_s(env, 4, 20, 50.0);   // 0.2-1.0 s
        const double late = -slope_db_s(env, 100, 160, 50.0); // 5-8 s
        CHECK(late > 0.0);
        CHECK(early >= 2.0 * late);
    }
}

TEST_CASE("PIANO dampers stop a key within DAMPER; keys above 88 ring on", "[piano][engine]") {
    model::PianoParams p;
    p.key_noise = 0.0f;
    for (const float damper_ms : {100.0f, 400.0f}) {
        p.damper_ms = damper_ms;
        const auto t = tables(p);
        const std::size_t hold = 24000; // 0.5 s, a multiple of the 32-frame render step
        for (const int note : {45, 72}) {
            const auto x = play(p, *t, note, 0.8f, hold, static_cast<std::size_t>(2.0 * kRate));
            const auto env = rms_db(x, 5.0);
            const std::size_t at = hold / 240;
            const double start = env[at - 1];
            std::size_t k = at;
            // 40 dB (2/3 of DAMPER): 60 dB would run into the voice's -80 dBFS silence cut-off.
            while (k < env.size() && env[k] > start - 40.0) {
                ++k;
            }
            REQUIRE(k < env.size());
            // Plus up to the 20 ms damper ramp and one 5 ms analysis window.
            CHECK(static_cast<double>(k - at) * 5.0 == Approx(damper_ms * 2.0 / 3.0).margin(30.0));
        }
        const auto x = play(p, *t, 90, 0.8f, hold, static_cast<std::size_t>(1.5 * kRate));
        const auto env = rms_db(x, 5.0);
        CHECK(env[(hold + 24000) / 240] > env[hold / 240 - 1] - 20.0); // 0.5 s after note-off: still sounding
    }
}

TEST_CASE("PIANO: harder hits are brighter, outside A0-C8 is silent", "[piano][engine]") {
    model::PianoParams p;
    const auto t = tables(p);
    double last = 0.0;
    for (const float vel : {0.2f, 0.6f, 1.0f}) {
        const auto x = play(p, *t, 57, vel, 1u << 30, 16384);
        const double c = dsp::analyze(x, 1, static_cast<unsigned>(kRate)).centroid_hz;
        CHECK(c > last);
        last = c;
    }
    CHECK(t->keys[20].loops == 0);
    CHECK(t->keys[109].loops == 0);
}

TEST_CASE("PIANO plays through the engine, allocation-free, and voices end", "[piano][realtime]") {
    model::Instrument inst = model::make_instrument(model::InstrumentKind::Piano, "P");
    engine::Engine e;
    e.prepare(static_cast<std::uint32_t>(kRate), 2);
    auto make = [&](float decay) {
        model::PianoParams p = inst.piano;
        p.decay = decay;
        auto s = std::make_unique<engine::EngineSnapshot>();
        auto& b = s->instruments[0];
        b = engine::sampler_block(nullptr, inst.sampler);
        b.kind = inst.kind;
        b.piano = p;
        s->piano_refs[0] = tables(p);
        b.piano_tables = s->piano_refs[0].get();
        return s;
    };
    const bool guard = rt::guard_enabled();
    if (guard) {
        rt::set_abort_on_violation(false);
    }
    const auto before = rt::violations();
    e.publish(make(1.0f));
    std::vector<float> out(engine::Engine::kMaxBlock * 2);
    for (int block = 0; block < 600; ++block) {
        if (block % 5 == 0) {
            e.send(engine::EngineCommand::midi_message(0x90, static_cast<std::uint8_t>(21 + (block * 7) % 88),
                                                       static_cast<std::uint8_t>(30 + block % 90), 0));
        }
        if (block % 7 == 0) {
            e.send(engine::EngineCommand::midi_message(0x80, static_cast<std::uint8_t>(21 + ((block - 5) * 7) % 88), 0,
                                                       0));
        }
        if (block % 40 == 0) {
            e.send(engine::EngineCommand::midi_message(0xB0, 64, block % 80 == 0 ? 127 : 0, 0));
        }
        if (block % 100 == 0) {
            e.publish(make(0.5f + static_cast<float>(block % 300) / 200.0f)); // tables built here, off the audio thread
        }
        const auto frames = static_cast<std::uint32_t>(block % 3 == 0 ? 64 : block % 3 == 1 ? 333 : 2048);
        e.process(out.data(), frames, 2, 1'000'000'000LL + block * 1'000'000LL);
        e.collect_garbage();
    }
    CHECK(rt::violations() == before);
    CHECK(std::all_of(out.begin(), out.end(), [](float x) { return std::isfinite(x); }));
    if (guard) {
        rt::set_abort_on_violation(true);
    }
    // Everything released (pedal up): all voices end, the undamped treble last.
    e.send(engine::EngineCommand::midi_message(0xB0, 64, 0, 0));
    for (int n = 0; n < 128; ++n) {
        e.send(engine::EngineCommand::midi_message(0x80, static_cast<std::uint8_t>(n), 0, 0));
    }
    for (int block = 0; block < static_cast<int>(12.0 * kRate / 2048); ++block) {
        e.process(out.data(), 2048, 2, 0);
    }
    CHECK(e.read_meters().voices == 0);
}

// --- K4: hammer, soundboard, excitation tables ----------------------------------------------------

namespace {

struct Contact {
    double ms = 0.0;
    double peak = 0.0;
    double impulse = 0.0; // N·s
};

Contact contact(const piano::HammerSetup& h) {
    const auto f = piano::hammer_force(h, kRate);
    Contact c;
    int first = -1;
    int last = -1;
    for (std::size_t i = 0; i < f.size(); ++i) {
        if (f[i] > 0.0f) {
            first = first < 0 ? static_cast<int>(i) : first;
            last = static_cast<int>(i);
        }
        c.peak = std::max(c.peak, static_cast<double>(f[i]));
        c.impulse += f[i] / kRate;
    }
    c.ms = (last - first + 1) * 1000.0 / kRate;
    return c;
}

} // namespace

TEST_CASE("hammer: a linear spring on a rigid string bounces in pi*sqrt(m/K)", "[piano][dsp]") {
    piano::HammerSetup h;
    h.exponent = 1.0;
    h.stiffness = 2e5;
    h.mass_kg = 0.01;
    h.impedance = 1e7; // the string point does not move
    h.period_s = 1.0;  // no reflections during the contact
    const Contact c = contact(h);
    CHECK(c.ms == Approx(std::numbers::pi * std::sqrt(h.mass_kg / h.stiffness) * 1000.0).epsilon(0.03));
    CHECK(c.impulse == Approx(2.0 * h.mass_kg * h.velocity).epsilon(0.01)); // elastic: momentum reversed
}

TEST_CASE("hammer: faster hits are shorter and disproportionately stronger", "[piano][dsp]") {
    for (const int note : {33, 60, 96}) {
        const Contact soft = contact(piano::hammer_for_key(note, 0.5, piano::layer_velocity(0, 8)));
        const Contact hard = contact(piano::hammer_for_key(note, 0.5, piano::layer_velocity(7, 8)));
        CHECK(hard.ms < soft.ms);
        CHECK(hard.peak / soft.peak > 5.0 / 0.3); // stiffening felt: peak grows faster than speed
        for (const auto& [c, v] : {std::pair{soft, 0.3}, std::pair{hard, 5.0}}) {
            const double m = piano::hammer_for_key(note, 0.5, v).mass_kg;
            CHECK(c.impulse > m * v);       // the hammer stops at least ...
            CHECK(c.impulse < 2.0 * m * v); // ... and cannot more than reverse
        }
        // HARDNESS makes the same hit shorter.
        CHECK(contact(piano::hammer_for_key(note, 1.0, 2.0)).ms < contact(piano::hammer_for_key(note, 0.0, 2.0)).ms);
    }
    CHECK(piano::layer_velocity(0, 8) == Approx(0.3));
    CHECK(piano::layer_velocity(7, 8) == Approx(5.0));
}

TEST_CASE("soundboard response: deterministic, decaying, mid-band", "[piano][dsp]") {
    const auto a = piano::soundboard_response(kRate, 0.2);
    const auto b = piano::soundboard_response(kRate, 0.2);
    REQUIRE(a.size() == static_cast<std::size_t>(0.2 * kRate));
    CHECK(a == b);
    auto energy = [&](std::size_t from, std::size_t to) {
        double e = 0.0;
        for (std::size_t i = from; i < to; ++i) {
            e += static_cast<double>(a[i]) * a[i];
        }
        return e;
    };
    const std::size_t tenth = a.size() / 10;
    CHECK(10.0 * std::log10(energy(9 * tenth, a.size()) / energy(0, tenth)) < -20.0);
    const double centroid = dsp::analyze(a, 1, static_cast<unsigned>(kRate)).centroid_hz;
    CHECK(centroid > 200.0);
    CHECK(centroid < 3000.0);
}

TEST_CASE("excitation tables: layers grow with velocity, BODY 0 is the bare hammer", "[piano][engine]") {
    const auto dry = engine::build_piano_excitation(0.5f, 0.0f, static_cast<std::uint32_t>(kRate));
    REQUIRE(dry->length > 0);
    for (int g = 0; g < engine::PianoExcitation::kGroups; ++g) {
        double last = 0.0;
        for (int l = 0; l < engine::PianoExcitation::kLayers; ++l) {
            const float* t = dry->table(g, l);
            double area = 0.0;
            for (std::size_t i = 0; i < dry->length; ++i) {
                area += t[i];
                REQUIRE(t[i] >= 0.0f); // a force only pushes
            }
            CHECK(area > last);
            last = area;
        }
        CHECK(last >= 1.0); // the loudest layer: unit magnitude at the fundamental, at least unit area
        CHECK(last <= 64.0 * 1.0001);
    }
    // The bare hammer equals its simulation, scaled.
    const auto f = piano::hammer_force(
        piano::hammer_for_key(engine::PianoExcitation::group_center(9), 0.5, piano::layer_velocity(3, 8)), kRate);
    const float* t = dry->table(9, 3);
    const double scale = t[f.size() / 3] / f[f.size() / 3];
    for (std::size_t i = 0; i < f.size(); ++i) {
        CHECK(t[i] == Approx(f[i] * scale).margin(1e-6));
    }
    CHECK(engine::PianoExcitation::group_of(21) == 0);
    CHECK(engine::PianoExcitation::group_of(108) == engine::PianoExcitation::kGroups - 1);
    // With the soundboard the table rings on after the hammer has left.
    const auto wet = engine::build_piano_excitation(0.5f, 1.0f, static_cast<std::uint32_t>(kRate));
    double tail = 0.0;
    for (std::size_t i = f.size() + 2400; i < wet->length; ++i) {
        tail += std::fabs(wet->table(9, 3)[i]);
    }
    CHECK(tail > 0.0);
}

TEST_CASE("snapshot builder: PIANO tables come from a job and stale tables keep playing", "[piano][engine]") {
    model::Document doc;
    doc.instruments[2] = model::make_instrument(model::InstrumentKind::Piano, "P");
    engine::SnapshotBuilder builder;
    const auto rate = static_cast<std::uint32_t>(kRate);
    CHECK_FALSE(builder.piano_wanted(doc, 0, rate)); // not a PIANO
    REQUIRE(builder.piano_wanted(doc, 2, rate));
    CHECK(builder.build(doc, rate)->instruments[2].piano_tables == nullptr); // nothing built yet: silent

    // What the App's worker does.
    const auto key = *builder.piano_wanted(doc, 2, rate);
    engine::PianoCache cache = builder.piano_cache();
    auto t = engine::build_piano_tables(doc.instruments[2].piano, rate, cache);
    const auto* first = t.get();
    builder.set_piano(2, key, std::move(t), cache);
    CHECK_FALSE(builder.piano_wanted(doc, 2, rate));
    CHECK(builder.build(doc, rate)->instruments[2].piano_tables == first);

    // An edit asks for new tables; until they come, the old ones play.
    doc.instruments[2].piano.decay = 2.0f;
    CHECK(builder.piano_wanted(doc, 2, rate));
    CHECK(builder.build(doc, rate)->instruments[2].piano_tables == first);
    builder.piano_now(doc, rate);
    const auto s = builder.build(doc, rate);
    CHECK(s->instruments[2].piano_tables != first);
    CHECK(s->instruments[2].piano_tables->excitation.get() == first->excitation.get()); // reused: same HARDNESS, BODY
    CHECK(s->instruments[2].playable());
    // Another rate: the old tables do not fit and are not used.
    CHECK(builder.build(doc, 96000)->instruments[2].piano_tables == nullptr);
}
