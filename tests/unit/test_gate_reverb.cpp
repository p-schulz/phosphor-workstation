#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

#include "dsp/fx_units.h"
#include "model/fx.h"

using namespace phos;

namespace {

constexpr float kRate = 48000.0f;

struct Stereo {
    std::vector<float> l;
    std::vector<float> r;
};

// Runs `in` (mono, both channels) through a GATE slot in 512-frame blocks.
Stereo run(const model::FxSlot& slot, const std::vector<float>& in, dsp::GateFx* keep = nullptr) {
    dsp::GateFx local(kRate);
    dsp::GateFx& fx = keep ? *keep : local;
    Stereo out{in, in};
    const dsp::FxContext ctx{&slot};
    for (std::size_t at = 0; at < in.size(); at += 512) {
        const std::size_t n = std::min<std::size_t>(512, in.size() - at);
        fx.process(out.l.data() + at, out.r.data() + at, n, ctx);
    }
    return out;
}

double rms_ms(const Stereo& s, double from_ms, double to_ms) {
    const auto a = static_cast<std::size_t>(from_ms * kRate / 1000.0);
    const auto b = std::min(s.l.size(), static_cast<std::size_t>(to_ms * kRate / 1000.0));
    double e = 0.0;
    for (std::size_t i = a; i < b; ++i) {
        e += 0.5 * (s.l[i] * s.l[i] + s.r[i] * s.r[i]);
    }
    return std::sqrt(e / static_cast<double>(std::max<std::size_t>(1, b - a)));
}

double db(double ratio) { return 20.0 * std::log10(std::max(ratio, 1e-12)); }

model::FxSlot gate(int mode, float time_ms, float mix = 1.0f) {
    model::FxSlot s = model::make_fx(model::FxType::Gate);
    s.p[0] = static_cast<float>(mode);
    s.p[1] = time_ms;
    s.p[4] = mix;
    return s;
}

// A snare-like hit: 15 ms of decaying noise at about -6 dBFS, then silence.
std::vector<float> hit(double seconds, float level = 0.5f) {
    std::vector<float> v(static_cast<std::size_t>(seconds * kRate));
    std::uint32_t state = 7;
    for (std::size_t i = 0; i < static_cast<std::size_t>(0.015 * kRate); ++i) {
        state = state * 1664525u + 1013904223u;
        const float n = static_cast<float>(state >> 8) * (2.0f / 16777216.0f) - 1.0f;
        v[i] = level * n * std::exp(-static_cast<float>(i) / (0.006f * kRate));
    }
    return v;
}

} // namespace

TEST_CASE("GATE NONLIN: a dense, flat burst that stops dead after TIME", "[fx][gate]") {
    std::vector<float> impulse(static_cast<std::size_t>(kRate));
    impulse[0] = 1.0f;
    const Stereo out = run(gate(1, 300.0f), impulse);
    const double early = rms_ms(out, 20, 150);
    const double late = rms_ms(out, 150, 290);
    const double after = rms_ms(out, 400, 900);
    WARN("NONLIN: body " << db(early) << " / " << db(late) << " dB, after TIME " << db(after / early) << " dB");
    CHECK(std::fabs(db(late / early)) < 3.0); // flat
    CHECK(db(after / early) < -60.0);         // gone
    // Left and right are different clouds (width).
    double lr = 0.0;
    double ll = 0.0;
    for (std::size_t i = 0; i < out.l.size(); ++i) {
        lr += out.l[i] * out.r[i];
        ll += out.l[i] * out.l[i];
    }
    CHECK(std::fabs(lr / ll) < 0.3);
}

TEST_CASE("GATE REVERSE: the burst swells up to TIME, then stops", "[fx][gate]") {
    std::vector<float> impulse(static_cast<std::size_t>(kRate));
    impulse[0] = 1.0f;
    const Stereo out = run(gate(2, 400.0f), impulse);
    const double first = rms_ms(out, 20, 200);
    const double second = rms_ms(out, 200, 390);
    const double after = rms_ms(out, 500, 1000);
    WARN("REVERSE: " << db(first) << " -> " << db(second) << " dB, after " << db(after / second) << " dB");
    CHECK(db(second / first) > 6.0);
    CHECK(db(after / second) < -60.0);
}

TEST_CASE("GATE GATED: the room opens on a hit, holds for TIME and slams shut", "[fx][gate]") {
    // The hit stays above THRESH for ~60 ms, the gate holds 250 ms after that and closes in ~40 ms.
    const Stereo out = run(gate(0, 250.0f), hit(1.0));
    const double open = rms_ms(out, 30, 230);
    const double shut = rms_ms(out, 420, 900);
    const double nonlin = rms_ms(run(gate(1, 250.0f), hit(1.0)), 30, 230);
    WARN("GATED: open " << db(open) << " dBFS (NONLIN " << db(nonlin) << "), shut " << db(shut / open) << " dB");
    CHECK(std::fabs(db(open / nonlin)) < 4.0); // both modes about as loud
    CHECK(db(shut / open) < -60.0);
    // The same room without the gate (threshold above the hit never opens it: silence) ...
    model::FxSlot closed = gate(0, 250.0f);
    closed.p[2] = 0.0f;
    CHECK(rms_ms(run(closed, hit(1.0)), 0, 1000) < 1e-6);
    // ... and a quiet signal below THRESH stays dry-only.
    CHECK(rms_ms(run(gate(0, 250.0f), hit(1.0, 0.02f)), 0, 1000) < 1e-6);
}

TEST_CASE("GATE TIME moves the cut-off", "[fx][gate]") {
    std::vector<float> impulse(static_cast<std::size_t>(kRate));
    impulse[0] = 1.0f;
    for (const float ms : {120.0f, 600.0f}) {
        INFO(ms << " ms");
        const Stereo out = run(gate(1, ms), impulse);
        const double body = rms_ms(out, ms * 0.2, ms * 0.9);
        CHECK(db(rms_ms(out, ms + 100, ms + 300) / body) < -60.0);
        CHECK(db(rms_ms(out, ms * 0.8, ms * 0.95) / body) > -6.0); // still there just before
    }
}

TEST_CASE("GATE at MIX 0 passes the dry signal", "[fx][gate]") {
    const std::vector<float> in = hit(0.5);
    const Stereo out = run(gate(0, 300.0f, 0.0f), in);
    for (std::size_t i = 0; i < in.size(); ++i) {
        REQUIRE(out.l[i] == in[i]);
    }
}
