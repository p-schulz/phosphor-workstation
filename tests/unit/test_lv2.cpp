// LV2 hosting (M10 P4) with the test bundle in tests/plugins (PHOS GAIN, PHOS SINE) and a bundle whose
// plugin aborts on instantiation (the scan's block list).

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "core/rt_guard.h"
#include "engine/engine.h"
#include "engine/snapshot_builder.h"
#include "model/workspace.h"
#include "plugins/catalog.h"
#include "plugins/lv2/lv2_plugin.h"
#include "plugins/plugin_host.h"

using namespace phos;
using Catch::Approx;
namespace fs = std::filesystem;

namespace {

constexpr std::uint32_t kRate = 48000;
const std::string kTestBundle = std::string(PHOS_TEST_LV2_DIR) + "/phos_test.lv2";
const std::string kCrashBundle = std::string(PHOS_TEST_LV2_DIR) + "/phos_crash.lv2";
const std::string kHangBundle = std::string(PHOS_TEST_LV2_DIR) + "/phos_hang.lv2";
constexpr const char* kGainUri = "urn:phosphor:test:gain";
constexpr const char* kSineUri = "urn:phosphor:test:sine";

// A host whose catalog holds the test bundle, scanned in this process.
plugins::PluginHost& test_host() {
    static plugins::PluginHost host;
    static const bool ready = (host.set_catalog([] {
        plugins::Catalog catalog;
        plugins::scan_modules(
            catalog, "LV2", {kTestBundle},
            [](const std::string& f, const std::string& p) { return plugins::PluginHost::scan_module(f, p); }, false);
        return catalog;
    }()),
                               true);
    (void)ready;
    return host;
}

model::PluginRef lv2_ref(std::uint32_t uid, const char* uri) {
    model::PluginRef r;
    r.uid = uid;
    r.format = "LV2";
    r.id = uri;
    r.name = uri;
    return r;
}

std::vector<float> run(engine::PluginInstance& p, bool with_input, std::uint32_t frames = 256,
                       engine::PluginTransport transport = {kRate, 120.0, false}) {
    std::vector<float> in(frames, 0.25f), l(frames), r(frames);
    const float* ins[2] = {in.data(), in.data()};
    float* outs[2] = {l.data(), r.data()};
    p.process(with_input ? ins : nullptr, outs, frames, transport);
    return l;
}

float peak(const std::vector<float>& v, std::size_t from = 0, std::size_t to = SIZE_MAX) {
    float p = 0.0f;
    for (std::size_t i = from; i < std::min(to, v.size()); ++i) {
        p = std::max(p, std::fabs(v[i]));
    }
    return p;
}

double frequency(engine::PluginInstance& p, int blocks = 48) {
    int n = 0;
    for (int b = 0; b < blocks; ++b) {
        const auto out = run(p, false);
        for (std::size_t i = 1; i < out.size(); ++i) {
            n += out[i - 1] < 0.0f && out[i] >= 0.0f ? 1 : 0;
        }
    }
    return n / (blocks * 256.0 / kRate);
}

const engine::PluginParamInfo* param(const engine::PluginInstance& p, const std::string& name) {
    const auto& params = p.processor()->params();
    auto it = std::find_if(params.begin(), params.end(), [&](const auto& i) { return i.name == name; });
    return it == params.end() ? nullptr : &*it;
}

} // namespace

TEST_CASE("the LV2 scan lists a bundle's plugins and finds bundles in PHOSPHOR_LV2_PATH", "[plugin][lv2]") {
    std::vector<plugins::PluginClass> classes;
    std::string error;
    REQUIRE(plugins::lv2::scan_bundle(kTestBundle, true, classes, error));
    REQUIRE(classes.size() == 2);
    std::sort(classes.begin(), classes.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
    const auto& gain = classes[0];
    const auto& sine = classes[1];
    CHECK(gain.id == kGainUri);
    CHECK(gain.name == "PHOS GAIN");
    CHECK(gain.vendor == "PHOSPHOR TESTS");
    CHECK(gain.version == "2.1");
    CHECK(gain.categories == "Fx|Amplifier");
    CHECK_FALSE(gain.instrument);
    CHECK(gain.loads);
    CHECK(sine.name == "PHOS SINE");
    CHECK(sine.instrument);
    CHECK(sine.categories == "Instrument");
    CHECK(sine.loads);

    ::setenv("PHOSPHOR_LV2_PATH", PHOS_TEST_LV2_DIR, 1);
    const auto bundles = plugins::lv2::find_bundles();
    ::unsetenv("PHOSPHOR_LV2_PATH");
    CHECK(std::count(bundles.begin(), bundles.end(), kTestBundle) == 1);
    CHECK(std::count(bundles.begin(), bundles.end(), kCrashBundle) == 1);
}

TEST_CASE("an LV2 effect processes, takes parameters, reports latency and output values", "[plugin][lv2]") {
    auto& host = test_host();
    auto ref = lv2_ref(1, kGainUri);
    auto gain = host.create(ref, kRate);
    REQUIRE(gain->loaded());
    CHECK(run(*gain, true)[100] == Approx(0.25f)); // GAIN 1.0 (the default)
    CHECK(gain->processor()->latency_frames() == 12);

    const auto* g = param(*gain, "Gain");
    REQUIRE(g);
    CHECK(g->default_value == Approx(0.5)); // 1.0 of 0..2
    CHECK_FALSE(param(*gain, "Latency")); // reportsLatency: not a parameter
    const auto* pk = param(*gain, "Peak");
    REQUIRE(pk);
    CHECK(pk->read_only);

    REQUIRE(gain->set_param(g->id, 1.0)); // 2.0
    CHECK(gain->processor()->param_text(g->id, 1.0) == "2.00");
    CHECK(run(*gain, true)[100] == Approx(0.5f));
    gain->processor()->idle(); // the peak output reaches the UI side
    CHECK(gain->processor()->param_value(pk->id) == Approx(0.25)); // 0.5 of 0..2

    // The state round trip keeps the port values.
    ref.state = std::make_shared<const std::vector<std::uint8_t>>(gain->processor()->save_state());
    REQUIRE(ref.state->size() > 4);
    auto again = host.create(ref, kRate);
    REQUIRE(again->loaded());
    CHECK(run(*again, true)[100] == Approx(0.5f));

    // A broken state gives a placeholder that keeps it (and passes audio through).
    ref.state = std::make_shared<const std::vector<std::uint8_t>>(std::vector<std::uint8_t>{1, 2, 3});
    auto broken = host.create(ref, kRate);
    CHECK_FALSE(broken->loaded());
    CHECK(broken->ref().state == ref.state);
    CHECK(run(*broken, true)[100] == Approx(0.25f));
}

TEST_CASE("an LV2 instrument plays notes at their offsets and maps list and log parameters", "[plugin][lv2]") {
    auto sine = test_host().create(lv2_ref(2, kSineUri), kRate);
    REQUIRE(sine->loaded());
    CHECK(peak(run(*sine, false)) == 0.0f);

    sine->add_event({100, 0x90, 69, 127});
    auto out = run(*sine, false);
    CHECK(peak(out, 0, 100) == 0.0f);                    // sample-accurate start
    CHECK(peak(out, 100) == Approx(0.5f).margin(0.01)); // LEVEL 0.5
    CHECK(frequency(*sine) == Approx(440.0).margin(8.0));

    const auto* level = param(*sine, "Level");
    const auto* wave = param(*sine, "Wave");
    REQUIRE(level);
    REQUIRE(wave);
    CHECK(level->units == "coef");
    CHECK(sine->processor()->param_value(level->id) == Approx(std::log(500.0) / std::log(1000.0))); // log scale
    CHECK(wave->steps == 1);
    CHECK(sine->processor()->param_text(wave->id, 1.0) == "SQUARE");
    REQUIRE(sine->set_param(wave->id, 1.0));
    CHECK(peak(run(*sine, false), 0) == Approx(0.5f)); // a square at LEVEL 0.5

    sine->add_event({0, 0x80, 69, 0});
    CHECK(peak(run(*sine, false)) == 0.0f);
}

TEST_CASE("an LV2 instrument's worker runs off the audio thread and its state restores", "[plugin][lv2]") {
    auto& host = test_host();
    auto ref = lv2_ref(3, kSineUri);
    auto sine = host.create(ref, kRate);
    REQUIRE(sine->loaded());
    sine->add_event({0, 0x90, 69, 127});
    sine->add_event({0, 0xB0, 20, 76}); // + 12 semitones, through the worker
    // The response arrives after a later run(): wait for the worker thread.
    bool shifted = false;
    for (int i = 0; i < 200 && !shifted; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        run(*sine, false);
        shifted = frequency(*sine, 8) > 700.0;
    }
    REQUIRE(shifted);
    CHECK(frequency(*sine) == Approx(880.0).margin(16.0));

    ref.state = std::make_shared<const std::vector<std::uint8_t>>(sine->processor()->save_state());
    auto again = host.create(ref, kRate);
    REQUIRE(again->loaded());
    again->add_event({0, 0x90, 69, 127});
    CHECK(frequency(*again) == Approx(880.0).margin(16.0)); // the transposition came back with the state
}

TEST_CASE("an LV2 instrument receives the transport as time:Position", "[plugin][lv2]") {
    auto sine = test_host().create(lv2_ref(4, kSineUri), kRate);
    REQUIRE(sine->loaded());
    const auto* tempo = param(*sine, "Tempo");
    REQUIRE(tempo);
    engine::PluginTransport t{kRate, 133.0, true, true, 0.0, 0.0, 4, 4};
    run(*sine, false, 256, t);
    sine->processor()->idle();
    CHECK(sine->processor()->param_value(tempo->id) * 400.0 == Approx(133.0));
}

TEST_CASE("LV2 plugins in the engine leave the allocation guard silent", "[plugin][lv2][engine]") {
    auto& host = test_host();
    model::Document doc;
    doc.plugins = {lv2_ref(5, kGainUri), lv2_ref(6, kSineUri)};
    doc.instruments[0].kind = model::InstrumentKind::Plugin;
    doc.instruments[0].plugin = 6;
    doc.song.tracks[0].inserts[0] = model::make_fx(model::FxType::Plugin);
    doc.song.tracks[0].inserts[0].plugin = 5;
    engine::SnapshotBuilder b;
    b.set_plugin_factory(&host);
    engine::Engine e;
    e.prepare(kRate, 2);
    e.publish(b.build(doc, kRate));
    const auto before = rt::violations();
    e.send(engine::EngineCommand::midi_message(0x90, 69, 127, 0));
    std::vector<float> out(4096 * 2);
    for (int i = 0; i < 16; ++i) {
        e.render_offline(out.data(), 4096, 2);
    }
    CHECK(peak(out) > 0.1f);
    CHECK(rt::violations() == before);
}

TEST_CASE("the LV2 scan runs bundles in a child process and blocks one that crashes", "[plugin][lv2]") {
    const fs::path tmp = fs::temp_directory_path() / "phos_scan_test_lv2";
    const auto runner = plugins::child_runner(PHOS_SCAN_CHILD, tmp, 20000);
    plugins::Catalog catalog;
    const auto report = plugins::scan_modules(catalog, "LV2", {kCrashBundle, kTestBundle}, runner, false);
    CHECK(report.scanned == 2);
    CHECK(report.blocked == 1);
    CHECK(report.classes == 2);
    REQUIRE(catalog.modules.size() == 2);
    CHECK(catalog.modules[0].status == plugins::ModuleStatus::Blocked);
    CHECK(catalog.modules[1].status == plugins::ModuleStatus::Ok);
    CHECK(catalog.find("LV2", kSineUri));
    fs::remove_all(tmp);
}

TEST_CASE("an LV2 plugin whose cleanup never returns is flagged by the scan and never cleaned up", "[plugin][lv2]") {
    const fs::path tmp = fs::temp_directory_path() / "phos_scan_test_lv2_hang";
    const auto runner = plugins::child_runner(PHOS_SCAN_CHILD, tmp, 20000);
    plugins::Catalog catalog;
    const auto report = plugins::scan_modules(catalog, "LV2", {kHangBundle}, runner, false);
    CHECK(report.blocked == 0);
    REQUIRE(catalog.modules.size() == 1);
    CHECK(catalog.modules[0].status == plugins::ModuleStatus::Ok);
    const auto* cls = catalog.find("LV2", "urn:phosphor:test:hang");
    REQUIRE(cls);
    CHECK(cls->loads);
    CHECK(cls->hangs_on_free);
    fs::remove_all(tmp);

    // Created from that catalog, the instance plays and is released without calling cleanup().
    plugins::PluginHost host;
    host.set_catalog(catalog);
    auto hang = host.create(lv2_ref(7, "urn:phosphor:test:hang"), kRate);
    REQUIRE(hang->loaded());
    CHECK(run(*hang, true)[100] == Approx(0.25f));
    hang.reset(); // would never return if cleanup() were called
}
