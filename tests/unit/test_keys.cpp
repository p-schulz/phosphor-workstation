// M12: modelled keys (PLAN.md §7.3 EPIANO / PIANO, §9 M12 AC).

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <filesystem>
#include <memory>
#include <numbers>
#include <vector>

#include "core/rt_guard.h"
#include "dsp/analysis.h"
#include "dsp/modal.h"
#include "engine/engine.h"
#include "engine/epiano_voice.h"
#include "engine/offline.h"
#include "io/project.h"
#include "model/wavetable.h"

using namespace phos;
using Catch::Approx;

namespace {

constexpr double kRate = 48000.0;
constexpr double kPi = std::numbers::pi;

// Rising zero crossings of `v`, linearly interpolated, in samples.
std::vector<double> rising_crossings(const std::vector<double>& v) {
    std::vector<double> t;
    for (std::size_t i = 1; i < v.size(); ++i) {
        if (v[i - 1] < 0.0 && v[i] >= 0.0) {
            t.push_back(static_cast<double>(i - 1) + v[i - 1] / (v[i - 1] - v[i]));
        }
    }
    return t;
}

double peak_between(const std::vector<double>& v, std::size_t from, std::size_t to) {
    double p = 0.0;
    for (std::size_t i = from; i < std::min(to, v.size()); ++i) {
        p = std::max(p, std::fabs(v[i]));
    }
    return p;
}

// Magnitude of harmonic h of a signal holding exactly `periods` periods.
double harmonic(const std::vector<double>& v, int periods, int h) {
    std::complex<double> acc;
    const double n = static_cast<double>(v.size());
    for (std::size_t i = 0; i < v.size(); ++i) {
        acc += v[i] * std::polar(1.0, -2.0 * kPi * h * periods * static_cast<double>(i) / n);
    }
    return std::abs(acc) * 2.0 / n;
}

double db(double x) { return 20.0 * std::log10(std::max(x, 1e-30)); }

// Mono render of one EPIANO voice (left channel), note-off after `hold_frames`.
std::vector<float> play(const model::EpianoParams& e, int note, float velocity, std::size_t hold_frames,
                        std::size_t frames) {
    model::Instrument inst = model::make_instrument(model::InstrumentKind::Epiano, "EP");
    inst.epiano = e;
    engine::EpianoVoice v;
    v.start(inst.sampler, inst.epiano, note, velocity, static_cast<float>(kRate), 1234u);
    std::vector<float> l(frames, 0.0f);
    std::vector<float> r(frames, 0.0f);
    for (std::size_t pos = 0; pos < frames; pos += 32) {
        if (pos == hold_frames) {
            v.release();
        }
        const std::size_t n = std::min<std::size_t>(32, frames - pos);
        v.render(l.data() + pos, r.data() + pos, n, inst.sampler, inst.epiano, 1.0);
    }
    return l;
}

// RMS in dB of 5 ms windows.
std::vector<double> rms_db(const std::vector<float>& x) {
    const std::size_t w = static_cast<std::size_t>(0.005 * kRate);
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

} // namespace

TEST_CASE("modal resonator rings at its frequency and decays by its T60", "[keys][dsp]") {
    for (const double hz : {41.2, 440.0, 3520.0}) {
        for (const double t60 : {0.5, 2.0}) {
            dsp::ModalResonator m;
            m.set(hz, dsp::t60_radius(t60, kRate), kRate);
            std::vector<double> y(static_cast<std::size_t>(kRate));
            for (std::size_t i = 0; i < y.size(); ++i) {
                y[i] = m.process(i == 0 ? 1.0 : 0.0);
            }
            // Unit amplitude: the impulse response is r^n·sin((n+1)w).
            double amp = 0.0;
            for (std::size_t i = 0; i < static_cast<std::size_t>(kRate / hz) + 2; ++i) {
                amp = std::max(amp, std::fabs(y[i]) / std::pow(m.radius(), static_cast<double>(i)));
            }
            CHECK(amp == Approx(1.0).margin(0.01)); // peak sampled on the grid: 3.5 kHz has 13.6 samples per period
            const auto t = rising_crossings(y);
            REQUIRE(t.size() > 20);
            const double measured = static_cast<double>(t.size() - 1) * kRate / (t.back() - t.front());
            CHECK(std::fabs(1200.0 * std::log2(measured / hz)) < 0.5); // cents
            // Envelope slope from the peaks of two cycles 0.25 s apart.
            const auto period = static_cast<std::size_t>(kRate / hz) + 2;
            const std::size_t a = static_cast<std::size_t>(0.1 * kRate);
            const std::size_t b = static_cast<std::size_t>(0.35 * kRate);
            const double slope_db_s = (db(peak_between(y, a, a + period)) - db(peak_between(y, b, b + period))) / 0.25;
            CHECK(60.0 / slope_db_s == Approx(t60).epsilon(0.05));
        }
    }
}

TEST_CASE("TINE pickup: centred gives only even harmonics, off centre the fundamental", "[keys][dsp]") {
    constexpr int kPeriods = 64;
    constexpr int kLen = 64; // samples per period
    auto pickup = [&](double u0, double swing) {
        std::vector<double> v(kPeriods * kLen);
        for (std::size_t i = 0; i < v.size(); ++i) {
            v[i] = dsp::tine_flux(u0 + swing * std::sin(2.0 * kPi * static_cast<double>(i) / kLen));
        }
        return v;
    };
    const auto centred = pickup(0.0, 0.5);
    CHECK(db(harmonic(centred, kPeriods, 1)) - db(harmonic(centred, kPeriods, 2)) < -80.0);
    CHECK(db(harmonic(centred, kPeriods, 3)) - db(harmonic(centred, kPeriods, 2)) < -80.0);
    const auto off = pickup(0.4, 0.5); // PICKUP 0.5
    const double h1 = harmonic(off, kPeriods, 1);
    CHECK(h1 > harmonic(off, kPeriods, 2));
    CHECK(db(harmonic(off, kPeriods, 2)) - db(h1) > -30.0);
}

TEST_CASE("REED pickup is linear when soft and asymmetric when hard", "[keys][dsp]") {
    CHECK(dsp::reed_pickup(0.001, 0.3) == Approx(0.001).epsilon(0.001));
    CHECK(dsp::reed_pickup(0.5, 0.5) > -dsp::reed_pickup(-0.5, 0.5));
}

TEST_CASE("EPIANO: harder hits are shorter and brighter", "[keys][engine]") {
    CHECK(engine::EpianoVoice::contact_ms(1.0f, 0.5f, 60) < engine::EpianoVoice::contact_ms(0.3f, 0.5f, 60));
    CHECK(engine::EpianoVoice::contact_ms(0.5f, 1.0f, 60) < engine::EpianoVoice::contact_ms(0.5f, 0.0f, 60));
    for (const auto m : {model::EpianoModel::Tine, model::EpianoModel::Reed, model::EpianoModel::Fm}) {
        model::EpianoParams e;
        e.model = m;
        double last = 0.0;
        for (const float vel : {0.2f, 0.6f, 1.0f}) {
            const auto x = play(e, 57, vel, 1u << 20, 16384);
            const auto a = dsp::analyze(x, 1, static_cast<unsigned>(kRate));
            CHECK(a.centroid_hz > last);
            last = a.centroid_hz;
        }
    }
}

TEST_CASE("EPIANO plays in tune with every model", "[keys][engine]") {
    for (const auto m : {model::EpianoModel::Tine, model::EpianoModel::Reed, model::EpianoModel::Fm}) {
        model::EpianoParams e;
        e.model = m;
        e.fm_index = 0.0f; // a pure carrier
        e.drive = 0.0f;
        const auto x = play(e, 57, 0.5f, 1u << 20, static_cast<std::size_t>(kRate)); // A3 = 220 Hz
        std::vector<double> d(x.begin() + 9600, x.end());
        const auto t = rising_crossings(d);
        REQUIRE(t.size() > 20);
        const double hz = static_cast<double>(t.size() - 1) * kRate / (t.back() - t.front());
        CHECK(std::fabs(1200.0 * std::log2(hz / 220.0)) < 2.0);
    }
}

TEST_CASE("EPIANO damper silences a note within DAMPER", "[keys][engine]") {
    for (const float damper_ms : {80.0f, 300.0f}) {
        for (const auto m : {model::EpianoModel::Tine, model::EpianoModel::Reed, model::EpianoModel::Fm}) {
            model::EpianoParams e;
            e.model = m;
            e.noise = 0.0f;
            e.damper_ms = damper_ms;
            const std::size_t hold = static_cast<std::size_t>(0.3 * kRate);
            const auto x = play(e, 48, 0.8f, hold, static_cast<std::size_t>(1.5 * kRate));
            const auto env = rms_db(x);
            const std::size_t at = hold / static_cast<std::size_t>(0.005 * kRate);
            const double start = env[at - 1];
            std::size_t k = at;
            while (k < env.size() && env[k] > start - 60.0) {
                ++k;
            }
            REQUIRE(k < env.size());
            const double t_ms = static_cast<double>(k - at) * 5.0;
            CHECK(t_ms == Approx(damper_ms).epsilon(0.2));
        }
    }
}

TEST_CASE("EPIANO voices end after the damper and after ringing out", "[keys][engine]") {
    model::Instrument inst = model::make_instrument(model::InstrumentKind::Epiano, "EP");
    auto e = std::make_unique<engine::Engine>();
    auto s = std::make_unique<engine::EngineSnapshot>();
    auto& b = s->instruments[0];
    b = engine::sampler_block(nullptr, inst.sampler);
    b.kind = inst.kind;
    b.epiano = inst.epiano;
    REQUIRE(b.playable());
    e->publish(std::move(s));
    std::vector<float> out(512 * 2);
    auto run = [&](double seconds) {
        for (int i = 0; i < static_cast<int>(seconds * kRate / 512); ++i) {
            e->render_offline(out.data(), 512, 2);
        }
    };
    e->send(engine::EngineCommand::midi_message(0x90, 60, 100, 0));
    e->send(engine::EngineCommand::midi_message(0x90, 96, 100, 0)); // C7: short ring
    run(0.1);
    CHECK(e->read_meters().voices == 2);
    e->send(engine::EngineCommand::midi_message(0x80, 60, 0, 0));
    run(0.5);
    CHECK(e->read_meters().voices == 1); // C4 damped
    run(4.0);
    CHECK(e->read_meters().voices == 0); // C7 rang out without a note-off
}

TEST_CASE("projects keep EPIANO and PIANO parameters", "[keys][project]") {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "phosphor_keys_test";
    fs::remove_all(dir);
    model::Document doc;
    doc.instruments[0] = model::make_instrument(model::InstrumentKind::Epiano, "REED");
    doc.instruments[0].epiano.model = model::EpianoModel::Reed;
    doc.instruments[0].epiano.drive = 0.8f;
    doc.instruments[0].epiano.damper_ms = 90.0f;
    doc.instruments[1] = model::make_instrument(model::InstrumentKind::Piano, "GRAND");
    doc.instruments[1].piano.stretch = false;
    doc.instruments[1].piano.unison_cents = 1.5f;
    std::string error;
    REQUIRE(io::save_project(dir / "K.phosphor", doc, &error));
    const auto loaded = io::load_project(dir / "K.phosphor", 48000, &error);
    REQUIRE(loaded);
    CHECK(loaded->instruments[0].kind == model::InstrumentKind::Epiano);
    CHECK(loaded->instruments[0].epiano == doc.instruments[0].epiano);
    CHECK(loaded->instruments[1].kind == model::InstrumentKind::Piano);
    CHECK(loaded->instruments[1].piano == doc.instruments[1].piano);
    CHECK(io::project_json(*loaded) == io::project_json(doc));
    fs::remove_all(dir);

    std::string v7 = R"({"schemaVersion": 7, "instruments": [{"name": "OLD", "kind": "SYNTH"}], "song": {}})";
    REQUIRE(io::migrate_project(v7, &error));
    CHECK(v7.find("\"schemaVersion\": " + std::to_string(io::kProjectSchemaVersion)) != std::string::npos);
}

TEST_CASE("EPIANO runs allocation-free with pedal, bends and snapshot swaps", "[keys][realtime]") {
    if (!rt::guard_enabled()) {
        SKIP("allocation guard is compiled in Debug builds only");
    }
    rt::set_abort_on_violation(false);
    const auto before = rt::violations();
    engine::Engine e;
    e.prepare(static_cast<std::uint32_t>(kRate), 2);
    auto snapshot = [](float decay) {
        auto s = std::make_unique<engine::EngineSnapshot>();
        for (int slot = 0; slot < 3; ++slot) {
            model::Instrument inst = model::make_instrument(model::InstrumentKind::Epiano, "EP");
            inst.epiano.model = static_cast<model::EpianoModel>(slot);
            inst.epiano.decay = decay;
            auto& b = s->instruments[static_cast<std::size_t>(slot)];
            b = engine::sampler_block(nullptr, inst.sampler);
            b.kind = inst.kind;
            b.epiano = inst.epiano;
        }
        return s;
    };
    e.publish(snapshot(1.0f));
    std::vector<float> out(engine::Engine::kMaxBlock * 2);
    for (int block = 0; block < 1500; ++block) {
        const auto ch = static_cast<std::uint8_t>(block % 3);
        if (block % 5 == 0) {
            e.send(engine::EngineCommand::midi_message(static_cast<std::uint8_t>(0x90 | ch),
                                                       static_cast<std::uint8_t>(30 + block % 70),
                                                       static_cast<std::uint8_t>(40 + block % 80), 0));
        }
        if (block % 7 == 0) {
            e.send(engine::EngineCommand::midi_message(static_cast<std::uint8_t>(0x80 | ch),
                                                       static_cast<std::uint8_t>(30 + (block - 5) % 70), 0, 0));
        }
        if (block % 40 == 0) { // sustain pedal down / up
            e.send(engine::EngineCommand::midi_message(0xB0, 64, block % 80 == 0 ? 127 : 0, 0));
        }
        if (block % 11 == 0) { // pitch bend
            e.send(engine::EngineCommand::midi_message(0xE0, 0, static_cast<std::uint8_t>(block % 128), 0));
        }
        if (block % 50 == 0) {
            e.publish(snapshot(0.5f + static_cast<float>(block % 200) / 100.0f));
        }
        const auto frames = static_cast<std::uint32_t>(block % 3 == 0 ? 64 : block % 3 == 1 ? 333 : 2048);
        e.process(out.data(), frames, 2, 1'000'000'000LL + block * 1'000'000LL);
        e.collect_garbage();
    }
    CHECK(rt::violations() == before);
    CHECK(std::all_of(out.begin(), out.end(), [](float x) { return std::isfinite(x); }));
    rt::set_abort_on_violation(true);
}

TEST_CASE("keys fixture: the render does not depend on the block size (offline equals live)", "[keys][render][ac]") {
    // PLAN.md M12 AC. Live playback and RENDER run the same Engine::process; live differs only in
    // the device's block size (the host clock times MIDI input, not the sequencer). TINE through
    // TREMOLO, REED, FM and a PIANO with tables and resonance at 64-1024 frames and an odd 333.
    std::string error;
    const auto doc = io::load_project(std::filesystem::path(PHOS_FIXTURE_DIR) / "keys.phosphor", 48000, &error);
    INFO(error);
    REQUIRE(doc);
    engine::SongRender opt;
    opt.tail_s = 1.0;
    const engine::Render ref = engine::render_song(*doc, opt);
    double peak = 0.0;
    for (const float x : ref.left) {
        peak = std::max(peak, static_cast<double>(std::fabs(x)));
    }
    CHECK(peak > 0.1);
    for (const std::uint32_t block : {64u, 128u, 333u, 1024u}) {
        CAPTURE(block);
        opt.block_frames = block;
        const engine::Render r = engine::render_song(*doc, opt);
        REQUIRE(r.left.size() == ref.left.size());
        double diff = 0.0;
        for (std::size_t i = 0; i < r.left.size(); ++i) {
            const double dl = r.left[i] - ref.left[i];
            const double dr = r.right[i] - ref.right[i];
            diff += dl * dl + dr * dr;
        }
        const double diff_db = 10.0 * std::log10(diff / (2.0 * static_cast<double>(r.left.size())) + 1e-30);
        CAPTURE(diff_db);
        CHECK(diff_db < -90.0); // the golden-audio tolerance (PLAN.md §10)
    }
}
