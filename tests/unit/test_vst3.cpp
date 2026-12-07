// VST3 hosting (M10 P1) with the test module in tests/plugins (PHOS TEST GAIN, PHOS TEST SINE) and a
// module whose factory aborts (the scan's block list).

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "core/rt_guard.h"
#include "engine/engine.h"
#include "engine/snapshot_builder.h"
#include "model/workspace.h"
#include "plugins/catalog.h"
#include "plugins/plugin_host.h"
#include "plugins/vst3/vst3_plugin.h"

using namespace phos;
using Catch::Approx;
namespace fs = std::filesystem;

namespace {

constexpr std::uint32_t kRate = 48000;
const std::string kTestModule = std::string(PHOS_TEST_VST3_DIR) + "/phos_test.vst3";
const std::string kCrashModule = std::string(PHOS_TEST_VST3_DIR) + "/phos_crash.vst3";

const plugins::PluginClass* by_name(const std::vector<plugins::PluginClass>& classes, const std::string& name) {
    auto it = std::find_if(classes.begin(), classes.end(), [&](const auto& c) { return c.name == name; });
    return it == classes.end() ? nullptr : &*it;
}

// A host whose catalog holds the test module, scanned in this process.
plugins::PluginHost& test_host() {
    static plugins::PluginHost host;
    static const bool ready = (host.set_catalog([] {
        plugins::Catalog catalog;
        plugins::scan_modules(
            catalog, "VST3", {kTestModule},
            [](const std::string& f, const std::string& p) { return plugins::PluginHost::scan_module(f, p); }, false);
        return catalog;
    }()),
                               true);
    (void)ready;
    return host;
}

model::PluginRef vst3_ref(std::uint32_t uid, const std::string& name) {
    std::vector<plugins::PluginClass> classes;
    std::string error;
    REQUIRE(plugins::vst3::scan_module(kTestModule, false, classes, error));
    const auto* c = by_name(classes, name);
    REQUIRE(c);
    model::PluginRef r;
    r.uid = uid;
    r.format = "VST3";
    r.id = c->id;
    r.name = c->name;
    r.vendor = c->vendor;
    return r;
}

// `frames` of a stereo block through `p` (in: a constant 0.25 on both channels, or nullptr).
std::vector<float> run(engine::PluginInstance& p, bool with_input, std::uint32_t frames = 256) {
    std::vector<float> in(frames, 0.25f), l(frames), r(frames);
    const float* ins[2] = {in.data(), in.data()};
    float* outs[2] = {l.data(), r.data()};
    p.process(with_input ? ins : nullptr, outs, frames, engine::PluginTransport{kRate, 120.0, false});
    return l;
}

float peak(const std::vector<float>& v, std::size_t from = 0) {
    float p = 0.0f;
    for (std::size_t i = from; i < v.size(); ++i) {
        p = std::max(p, std::fabs(v[i]));
    }
    return p;
}

} // namespace

TEST_CASE("the VST3 scan lists a module's effect and instrument classes", "[plugin][vst3]") {
    std::vector<plugins::PluginClass> classes;
    std::string error;
    REQUIRE(plugins::vst3::scan_module(kTestModule, true, classes, error));
    CHECK(classes.size() == 2); // the controller class is not a plugin
    const auto* gain = by_name(classes, "PHOS TEST GAIN");
    const auto* sine = by_name(classes, "PHOS TEST SINE");
    REQUIRE(gain);
    REQUIRE(sine);
    CHECK_FALSE(gain->instrument);
    CHECK(sine->instrument);
    CHECK(gain->loads);
    CHECK(sine->loads);
    CHECK(gain->vendor == "PHOSPHOR TESTS"); // from the factory when the class has none
    CHECK(sine->categories == "Instrument|Synth");
    CHECK(gain->id.size() == 32);
}

TEST_CASE("a VST3 effect processes, takes parameters and restores its state", "[plugin][vst3]") {
    auto& host = test_host();
    auto ref = vst3_ref(1, "PHOS TEST GAIN");
    auto gain = host.create(ref, kRate);
    REQUIRE(gain->loaded());
    CHECK(run(*gain, true)[100] == Approx(0.25f)); // GAIN 0.5 = unity
    REQUIRE(gain->post_param(0, 1.0));
    CHECK(run(*gain, true)[100] == Approx(0.5f));

    // The state round trip: a new instance from the saved state plays the same.
    ref.state = std::make_shared<const std::vector<std::uint8_t>>(gain->processor()->save_state());
    REQUIRE(ref.state->size() > 12);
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

TEST_CASE("a VST3 instrument plays notes at their offsets, maps CC and stops on all-notes-off", "[plugin][vst3]") {
    auto& host = test_host();
    auto sine = host.create(vst3_ref(2, "PHOS TEST SINE"), kRate);
    REQUIRE(sine->loaded());
    CHECK(peak(run(*sine, false)) == 0.0f);

    sine->add_event({100, 0x90, 69, 127});
    auto out = run(*sine, false);
    CHECK(peak(std::vector<float>(out.begin(), out.begin() + 100)) == 0.0f); // sample-accurate start
    CHECK(peak(out, 100) == Approx(0.5f).margin(0.01));                      // LEVEL 0.5

    sine->add_event({0, 0xB0, 7, 127}); // CC 7 -> LEVEL (IMidiMapping)
    CHECK(peak(run(*sine, false)) == Approx(1.0f).margin(0.01));

    sine->add_event({0, 0xB0, 123, 0}); // all notes off: the host ends the held notes itself
    CHECK(peak(run(*sine, false)) == 0.0f);

    // The controller saw the restored component state (setComponentState).
    auto ref = vst3_ref(2, "PHOS TEST SINE");
    ref.state = std::make_shared<const std::vector<std::uint8_t>>(sine->processor()->save_state());
    auto again = host.create(ref, kRate);
    again->add_event({0, 0x90, 69, 127});
    CHECK(peak(run(*again, false)) == Approx(1.0f).margin(0.01));
}

TEST_CASE("a MIDI program change sets a VST3 instrument's program parameter", "[plugin][vst3]") {
    auto sine = test_host().create(vst3_ref(3, "PHOS TEST SINE"), kRate);
    REQUIRE(sine->loaded());
    auto crossings = [&](std::uint8_t program) {
        sine->add_event({0, 0xC0, program, 0});
        sine->add_event({0, 0x90, 69, 127});
        int n = 0;
        for (int b = 0; b < 48; ++b) { // 0.256 s
            const auto out = run(*sine, false);
            for (std::size_t i = 1; i < out.size(); ++i) {
                n += out[i - 1] < 0.0f && out[i] >= 0.0f ? 1 : 0;
            }
        }
        return n / 0.256;
    };
    CHECK(crossings(0) == Approx(440.0).margin(8.0));
    CHECK(crossings(1) == Approx(880.0).margin(8.0));  // program 2: second harmonic
    CHECK(crossings(9) == Approx(1760.0).margin(8.0)); // past the last program: the last one
}

TEST_CASE("a VST3 plugin's parameters: list, values, and MIDI-mapped changes on its UI side", "[plugin][vst3]") {
    auto sine = test_host().create(vst3_ref(4, "PHOS TEST SINE"), kRate);
    REQUIRE(sine->loaded());
    const auto& params = sine->processor()->params();
    REQUIRE(params.size() == 2);
    CHECK(params[0].name == "LEVEL");
    CHECK(params[0].default_value == 0.5);
    CHECK(params[1].name == "PROGRAM");
    CHECK(params[1].program);
    CHECK(params[1].steps == 3);

    REQUIRE(sine->set_param(0, 1.0)); // UI side at once, audio side with the next block
    CHECK(sine->processor()->param_value(0) == 1.0);
    sine->add_event({0, 0x90, 69, 127});
    CHECK(peak(run(*sine, false)) == Approx(1.0f).margin(0.01));

    sine->add_event({0, 0xB0, 7, 0}); // CC 7 -> LEVEL on the audio thread
    CHECK(peak(run(*sine, false), 64) == 0.0f);
    CHECK(sine->processor()->param_value(0) == 1.0); // the UI side learns of it in idle()
    sine->processor()->idle();
    CHECK(sine->processor()->param_value(0) == 0.0);
}

TEST_CASE("a VST3 insert in the engine leaves the allocation guard silent", "[plugin][vst3][engine]") {
    auto& host = test_host();
    model::Document doc;
    doc.plugins = {vst3_ref(5, "PHOS TEST GAIN"), vst3_ref(6, "PHOS TEST SINE")};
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

TEST_CASE("the scan runs modules in a child process and blocks one that crashes", "[plugin][vst3]") {
    const fs::path tmp = fs::temp_directory_path() / "phos_scan_test";
    const auto runner = plugins::child_runner(PHOS_SCAN_CHILD, tmp, 20000);
    plugins::Catalog catalog;
    auto report = plugins::scan_modules(catalog, "VST3", {kCrashModule, kTestModule}, runner, false);
    CHECK(report.scanned == 2);
    CHECK(report.blocked == 1);
    CHECK(report.classes == 2);
    REQUIRE(catalog.modules.size() == 2);
    CHECK(catalog.modules[0].status == plugins::ModuleStatus::Blocked);
    CHECK(catalog.modules[1].status == plugins::ModuleStatus::Ok);
    const plugins::CatalogModule* module = nullptr;
    CHECK(catalog.find("VST3", catalog.modules[1].classes[0].id, &module));
    CHECK(module == &catalog.modules[1]);

    // Unchanged modules are kept, blocked ones too (until a retry).
    report = plugins::scan_modules(catalog, "VST3", {kCrashModule, kTestModule}, runner, false);
    CHECK(report.scanned == 0);
    CHECK(report.kept == 2);
    report = plugins::scan_modules(catalog, "VST3", {kCrashModule, kTestModule}, runner, true);
    CHECK(report.scanned == 1);
    CHECK(report.blocked == 1);

    // The catalog file round trip; a removed module leaves the catalog.
    const fs::path file = tmp / "plugins.json";
    REQUIRE(plugins::save_catalog(file, catalog, nullptr));
    plugins::Catalog loaded;
    REQUIRE(plugins::load_catalog(file, loaded, nullptr));
    REQUIRE(loaded.modules.size() == 2);
    CHECK(loaded.modules[1].classes.size() == 2);
    CHECK(loaded.modules[0].status == plugins::ModuleStatus::Blocked);
    report = plugins::scan_modules(loaded, "VST3", {kTestModule}, runner, false);
    CHECK(loaded.modules.size() == 1);
    fs::remove_all(tmp);
}

TEST_CASE("a hung scan child is killed after the timeout", "[plugin]") {
    CHECK(plugins::run_child({"/bin/sh", "-c", "exit 3"}, 5000) == 3);
    CHECK(plugins::run_child({"/bin/sh", "-c", "sleep 10"}, 200) == -1);
    CHECK(plugins::run_child({"/nonexistent/phosphor"}, 1000) != 0);
}
