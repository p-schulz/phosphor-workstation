// Effect units (PLAN.md §7.5): parameter table, CHORUS, TAPE, CRUSH, LOFI, PLATE, DELAY, DUCK, TREMOLO, WIDE and
// that every unit runs allocation-free. GATE has its own file (test_gate_reverb.cpp).

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

#include "core/rt_guard.h"
#include "dsp/fx_units.h"
#include "model/fx.h"
#include "test_signals.h"

using namespace phos;
using namespace phos::test;

namespace {

struct Noise {
    std::uint32_t state = 7;
    float next() {
        state = state * 1664525u + 1013904223u;
        return static_cast<float>(state >> 8) / 8388608.0f - 1.0f;
    }
};

struct Stereo {
    std::vector<float> l;
    std::vector<float> r;
};

// Runs `unit` over `in` in 256-frame blocks (the engine's typical block).
Stereo run_fx(dsp::FxUnit& unit, const model::FxSlot& slot, Stereo in, double bpm = 120.0,
              const Stereo* side = nullptr) {
    for (std::size_t pos = 0; pos < in.l.size(); pos += 256) {
        const std::size_t n = std::min<std::size_t>(256, in.l.size() - pos);
        dsp::FxContext ctx{&slot, bpm, side ? side->l.data() + pos : nullptr, side ? side->r.data() + pos : nullptr};
        unit.process(in.l.data() + pos, in.r.data() + pos, n, ctx);
    }
    return in;
}

Stereo impulse(std::size_t frames) {
    Stereo s{std::vector<float>(frames), std::vector<float>(frames)};
    s.l[0] = s.r[0] = 1.0f;
    return s;
}

} // namespace

TEST_CASE("FX parameter table: defaults in range, names round-trip", "[vapor][fx]") {
    for (int t = 0; t < model::kFxTypes; ++t) {
        const auto type = static_cast<model::FxType>(t);
        model::FxType back{};
        REQUIRE(model::fx_from_name(model::fx_name(type), back));
        CHECK(back == type);
        const model::FxSlot s = model::make_fx(type);
        model::FxSlot c = s;
        model::clamp_fx(c);
        CHECK(c == s);
    }
    model::FxType none{};
    CHECK_FALSE(model::fx_from_name("FLANGER", none));
}

TEST_CASE("CRUSH quantises to BITS and holds samples at RATE", "[vapor][fx]") {
    dsp::CrushFx fx(kRate);
    model::FxSlot slot = model::make_fx(model::FxType::Crush);
    slot.p = {4.0f, 8000.0f, 0.0f, 0.0f, 1.0f};
    auto s = sine(1000.0, 4800);
    const Stereo out = run_fx(fx, slot, Stereo{s, s});
    for (std::size_t i = 0; i < out.l.size(); ++i) {
        const float q = out.l[i] * 8.0f; // 2^(4-1) steps per polarity
        REQUIRE(std::fabs(q - std::round(q)) < 1e-5f);
    }
    int changes = 0;
    for (std::size_t i = 1; i < out.l.size(); ++i) {
        changes += out.l[i] != out.l[i - 1];
    }
    CHECK(changes <= 4800 / 6 + 1); // at most one new value per 6 frames (48000 / 8000)
}

TEST_CASE("LOFI low-passes: 5 kHz down by more than 18 dB at CUTOFF 500 Hz, 100 Hz passes", "[vapor][fx]") {
    model::FxSlot slot = model::make_fx(model::FxType::Lofi);
    slot.p = {500.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    for (const double hz : {100.0, 5000.0}) {
        dsp::LofiFx fx(kRate);
        const auto s = sine(hz, kRate / 2);
        const Stereo out = run_fx(fx, slot, Stereo{s, s});
        const double gain_db = 20.0 * std::log10(rms(out.l, kRate / 4, kRate / 2) / rms(s, kRate / 4, kRate / 2));
        if (hz < 1000.0) {
            CHECK(gain_db > -1.0);
        } else {
            CHECK(gain_db < -18.0);
        }
    }
}

TEST_CASE("DELAY repeats on the beat grid, ping-pong alternates sides, feedback decays", "[vapor][fx]") {
    dsp::DelayFx fx(kRate);
    model::FxSlot slot = model::make_fx(model::FxType::Delay);
    slot.p = {2.0f /* 1/8 */, 0.5f, 20000.0f, 1.0f /* ping */, 1.0f /* wet only */};
    const Stereo out = run_fx(fx, slot, impulse(kRate), 120.0);
    const std::size_t eighth = kRate / 4; // 1/8 at 120 BPM = 0.25 s
    const auto peak_near = [](const std::vector<float>& v, std::size_t at) {
        float m = 0.0f;
        for (std::size_t i = at - 3; i <= at + 3; ++i) {
            m = std::max(m, std::fabs(v[i]));
        }
        return m;
    };
    CHECK(peak_near(out.l, eighth) > 0.3f);       // first repeat: left
    CHECK(peak_near(out.r, eighth) < 0.01f);
    CHECK(peak_near(out.r, 2 * eighth) > 0.1f);   // second: right, quieter
    CHECK(peak_near(out.r, 2 * eighth) < peak_near(out.l, eighth));
    CHECK(rms(out.l, 1, eighth - 8) < 1e-6);      // nothing before the first repeat
}

TEST_CASE("PLATE: a decaying, decorrelated stereo tail; longer DECAY rings longer", "[vapor][fx]") {
    const auto tail = [](float decay, Stereo* keep) {
        dsp::PlateFx fx(kRate);
        model::FxSlot slot = model::make_fx(model::FxType::Plate);
        slot.p = {decay, 0.3f, 0.0f, 1.0f, 1.0f};
        const Stereo out = run_fx(fx, slot, impulse(kRate * 3));
        if (keep) {
            *keep = out;
        }
        return std::pair{rms(out.l, kRate / 10, kRate / 2), rms(out.l, kRate * 2, kRate * 3)};
    };
    Stereo out;
    const auto [early_short, late_short] = tail(0.4f, nullptr);
    const auto [early_long, late_long] = tail(0.9f, &out);
    CHECK(early_long > 1e-4);
    CHECK(late_long < early_long);         // decays
    CHECK(late_long > 10.0 * late_short);  // a longer decay rings longer
    CHECK(early_short > 0.0);
    double corr = 0.0;
    double el = 0.0;
    double er = 0.0;
    for (std::size_t i = kRate / 10; i < kRate; ++i) {
        corr += static_cast<double>(out.l[i]) * out.r[i];
        el += static_cast<double>(out.l[i]) * out.l[i];
        er += static_cast<double>(out.r[i]) * out.r[i];
    }
    CHECK(std::fabs(corr / std::sqrt(el * er)) < 0.5); // wide, not mono
    for (std::size_t i = 0; i < out.l.size(); ++i) {
        REQUIRE(std::isfinite(out.l[i]));
    }
}

TEST_CASE("CHORUS and TAPE at MIX 0 pass the input unchanged; TAPE wow bends the pitch", "[vapor][fx]") {
    const auto s = sine(1000.0, kRate);
    for (const auto type : {model::FxType::Chorus, model::FxType::Tape}) {
        auto unit = dsp::make_fx_unit(type, kRate);
        model::FxSlot slot = model::make_fx(type);
        slot.p[4] = 0.0f;
        const Stereo out = run_fx(*unit, slot, Stereo{s, s});
        CHECK(out.l == s);
    }
    dsp::TapeFx tape(kRate);
    model::FxSlot slot = model::make_fx(model::FxType::Tape);
    slot.p = {1.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    const Stereo out = run_fx(tape, slot, Stereo{sine(1000.0, kRate * 3), sine(1000.0, kRate * 3)});
    double lo = 1e9;
    double hi = 0.0;
    for (std::size_t w = kRate / 2; w + kRate / 10 < out.l.size(); w += kRate / 10) {
        const double f = zero_cross_hz(out.l, w, w + kRate / 10);
        lo = std::min(lo, f);
        hi = std::max(hi, f);
    }
    CHECK(hi - lo > 5.0);  // audible wow (several Hz around 1 kHz)
    CHECK(hi - lo < 60.0); // but not a vibrato
}

TEST_CASE("DUCK pulls the level down while the source track plays", "[vapor][fx]") {
    dsp::DuckFx fx(kRate);
    model::FxSlot slot = model::make_fx(model::FxType::Duck);
    slot.p = {0.0f, 1.0f, 100.0f, -30.0f, 0.0f};
    const auto s = sine(200.0, kRate);
    Stereo side{std::vector<float>(kRate), std::vector<float>(kRate)};
    for (std::size_t i = kRate / 2; i < kRate / 2 + 2400; ++i) {
        side.l[i] = side.r[i] = 0.9f; // a loud 50 ms hit
    }
    const Stereo out = run_fx(fx, slot, Stereo{s, s}, 120.0, &side);
    CHECK(rms(out.l, kRate / 4, kRate / 2 - 100) == Catch::Approx(rms(s, kRate / 4, kRate / 2 - 100)));
    CHECK(rms(out.l, kRate / 2 + 200, kRate / 2 + 2400) < 0.1 * rms(s, kRate / 2 + 200, kRate / 2 + 2400));
    CHECK(rms(out.l, kRate * 9 / 10, kRate) > 0.9 * rms(s, kRate * 9 / 10, kRate)); // recovered
}

TEST_CASE("TREMOLO: RATE cycles per second, never boosts; PHASE 0 tremolo, 180 auto-pan", "[vapor][fx][keys]") {
    const Stereo dc{std::vector<float>(kRate, 1.0f), std::vector<float>(kRate, 1.0f)};
    model::FxSlot slot = model::make_fx(model::FxType::Tremolo);
    slot.p = {5.0f, 1.0f, 0.0f, 0.0f, 0.0f};
    {
        dsp::TremoloFx fx(kRate);
        const Stereo out = run_fx(fx, slot, dc);
        CHECK(out.l == out.r);
        CHECK(*std::max_element(out.l.begin(), out.l.end()) <= 1.0f);
        CHECK(*std::max_element(out.l.begin(), out.l.end()) > 0.999f);
        CHECK(*std::min_element(out.l.begin(), out.l.end()) < 0.001f);
        int cycles = 0;
        for (std::size_t i = 1; i < out.l.size(); ++i) {
            cycles += out.l[i - 1] < 0.5f && out.l[i] >= 0.5f;
        }
        CHECK(cycles == 5);
    }
    {
        slot.p[2] = 180.0f;
        dsp::TremoloFx fx(kRate);
        const Stereo out = run_fx(fx, slot, dc);
        float worst = 0.0f;
        for (std::size_t i = 0; i < out.l.size(); ++i) {
            worst = std::max(worst, std::fabs(out.l[i] + out.r[i] - 1.0f));
        }
        CHECK(worst < 1e-4f); // the level moves from side to side, the sum stays
        CHECK(*std::min_element(out.r.begin(), out.r.end()) < 0.001f);
    }
    {
        slot.p[1] = 0.0f;
        dsp::TremoloFx fx(kRate);
        const auto s = sine(440.0, kRate);
        const Stereo out = run_fx(fx, slot, Stereo{s, s});
        CHECK(out.l == s);
        CHECK(out.r == s);
    }
}

TEST_CASE("WIDE: side gain, mono sum kept, bass side removed, SPACE widens a mono source", "[fx]") {
    Noise noise;
    Stereo in{std::vector<float>(kRate), std::vector<float>(kRate)};
    for (std::size_t i = 0; i < in.l.size(); ++i) {
        in.l[i] = noise.next() * 0.5f;
        in.r[i] = noise.next() * 0.5f;
    }
    model::FxSlot slot = model::make_fx(model::FxType::Wide);
    auto max_diff = [](const Stereo& a, const Stereo& b, float sign) {
        float worst = 0.0f;
        for (std::size_t i = 0; i < a.l.size(); ++i) {
            worst = std::max(worst, std::fabs((a.l[i] + sign * a.r[i]) - (b.l[i] + sign * b.r[i])));
        }
        return worst;
    };
    SECTION("WIDTH 1, SPACE 0, MONO 0 passes the signal") {
        slot.p = {1.0f, 0.0f, 0.0f, 15.0f, 0.0f};
        dsp::WideFx fx(kRate);
        const Stereo out = run_fx(fx, slot, in);
        for (std::size_t i = 0; i < in.l.size(); ++i) {
            REQUIRE(out.l[i] == Catch::Approx(in.l[i]).margin(1e-6));
            REQUIRE(out.r[i] == Catch::Approx(in.r[i]).margin(1e-6));
        }
    }
    SECTION("WIDTH scales the side; WIDTH 0 is mono") {
        dsp::WideFx fx2(kRate);
        slot.p = {2.0f, 0.0f, 0.0f, 15.0f, 0.0f};
        const Stereo wide = run_fx(fx2, slot, in);
        Stereo twice = in;
        for (std::size_t i = 0; i < in.l.size(); ++i) { // L - R doubles
            twice.l[i] = 2.0f * in.l[i];
            twice.r[i] = 2.0f * in.r[i];
        }
        CHECK(max_diff(wide, twice, -1.0f) < 1e-5f);
        dsp::WideFx fx0(kRate);
        slot.p[0] = 0.0f;
        const Stereo mono = run_fx(fx0, slot, in);
        CHECK(mono.l == mono.r);
    }
    SECTION("the mono sum L + R never changes") {
        slot.p = {2.0f, 300.0f, 1.0f, 7.5f, 0.0f};
        dsp::WideFx fx(kRate);
        CHECK(max_diff(run_fx(fx, slot, in), in, 1.0f) < 1e-5f);
    }
    SECTION("MONO takes the bass out of the side, not the mid") {
        slot.p = {1.0f, 200.0f, 0.0f, 15.0f, 0.0f};
        const auto low = sine(50.0, kRate);
        const auto high = sine(2000.0, kRate);
        auto side_gain_db = [&](const std::vector<float>& s) { // input: S = s, M = 0 (L = s, R = -s)
            std::vector<float> neg(s.size());
            std::transform(s.begin(), s.end(), neg.begin(), [](float v) { return -v; });
            dsp::WideFx fx(kRate);
            const Stereo out = run_fx(fx, slot, Stereo{s, neg});
            return 20.0 * std::log10(rms(out.l, kRate / 2, kRate) / rms(s, kRate / 2, kRate));
        };
        CHECK(side_gain_db(low) < -20.0);           // two octaves under a 12 dB/oct high-pass: ~-24 dB
        CHECK(std::fabs(side_gain_db(high)) < 0.1); // far above it: untouched
        dsp::WideFx fx(kRate);
        const Stereo out = run_fx(fx, slot, Stereo{low, low}); // a centred bass passes
        CHECK(out.l == low);
        CHECK(out.r == low);
    }
    SECTION("SPACE makes a centred source stereo") {
        slot.p = {1.0f, 0.0f, 0.5f, 15.0f, 0.0f};
        const Stereo centre{in.l, in.l};
        dsp::WideFx fx(kRate);
        const Stereo out = run_fx(fx, slot, centre);
        double lr = 0.0, ll = 0.0, rr = 0.0;
        for (std::size_t i = kRate / 10; i < out.l.size(); ++i) {
            lr += double(out.l[i]) * out.r[i];
            ll += double(out.l[i]) * out.l[i];
            rr += double(out.r[i]) * out.r[i];
        }
        const double corr = lr / std::sqrt(ll * rr); // white noise: (1 - SPACE^2) / (1 + SPACE^2) = 0.6
        CHECK(corr == Catch::Approx(0.6).margin(0.03));
        CHECK(max_diff(out, centre, 1.0f) < 1e-5f);
    }
}

TEST_CASE("Every FX unit processes allocation-free and stays finite", "[vapor][fx][realtime]") {
    std::vector<std::unique_ptr<dsp::FxUnit>> units;
    std::vector<model::FxSlot> slots;
    for (int t = 1; t < model::kFxTypes; ++t) {
        units.push_back(dsp::make_fx_unit(static_cast<model::FxType>(t), kRate));
        slots.push_back(model::make_fx(static_cast<model::FxType>(t)));
    }
    CHECK(dsp::make_fx_unit(model::FxType::Off, kRate) == nullptr);
    std::vector<float> l(2048);
    std::vector<float> r(2048);
    Noise noise;
    rt::set_abort_on_violation(false);
    const auto before = rt::violations();
    {
        rt::Scope realtime;
        for (int block = 0; block < 50; ++block) {
            for (std::size_t i = 0; i < l.size(); ++i) {
                l[i] = noise.next() * 0.8f;
                r[i] = noise.next() * 0.8f;
            }
            for (std::size_t u = 0; u < units.size(); ++u) {
                const dsp::FxContext ctx{&slots[u], 97.0, l.data(), r.data()};
                units[u]->process(l.data(), r.data(), l.size(), ctx);
            }
        }
    }
    CHECK(rt::violations() == before);
    rt::set_abort_on_violation(true);
    for (std::size_t i = 0; i < l.size(); ++i) {
        REQUIRE(std::isfinite(l[i]));
        REQUIRE(std::fabs(l[i]) < 20.0f);
    }
}
