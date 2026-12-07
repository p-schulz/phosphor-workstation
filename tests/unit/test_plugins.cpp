// External plugins, engine side (M10 P0): two test plugins written straight against
// engine::PluginProcessor (no SDK), a factory for them, and the engine wiring around them.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

#include "core/rt_guard.h"
#include "engine/engine.h"
#include "engine/plugin.h"
#include "engine/snapshot_builder.h"
#include "io/project.h"
#include "model/workspace.h"

using namespace phos;
using Catch::Approx;

namespace {

constexpr std::uint32_t kRate = 48000;

// GAIN: out = in x gain; parameter 0 is the gain (default 0.5). Allocates in process() when asked,
// as some real plugins do.
class GainPlugin final : public engine::PluginProcessor {
public:
    bool allocate = false;
    void process(const float* const* in, float* const* out, std::uint32_t frames, std::span<const engine::PluginEvent>,
                 std::span<const engine::PluginParam> params, const engine::PluginTransport&) noexcept override {
        for (const auto& p : params) {
            gain_ = p.id == 0 ? static_cast<float>(p.value) : gain_;
        }
        if (allocate) {
            std::vector<float> scratch(frames); // a real allocation on the audio thread
            scratch[0] = 1.0f;
        }
        for (int c = 0; c < 2; ++c) {
            for (std::uint32_t i = 0; i < frames; ++i) {
                out[c][i] = in[c][i] * gain_;
            }
        }
    }

private:
    float gain_ = 0.5f;
};

// SINE: a mono-voice sine instrument; note-on starts it at the note's pitch, note-off and CC 123 stop it.
class SinePlugin final : public engine::PluginProcessor {
public:
    void process(const float* const*, float* const* out, std::uint32_t frames,
                 std::span<const engine::PluginEvent> events, std::span<const engine::PluginParam>,
                 const engine::PluginTransport& t) noexcept override {
        for (const auto& e : events) {
            const int type = e.status & 0xF0;
            if (type == 0x90 && e.data2 > 0) {
                hz_ = 440.0 * std::exp2((e.data1 - 69) / 12.0);
                on_ = true;
            } else if (type == 0x80 || type == 0x90 || (type == 0xB0 && e.data1 == 123)) {
                on_ = false;
            }
        }
        for (std::uint32_t i = 0; i < frames; ++i) {
            const float v = on_ ? static_cast<float>(0.5 * std::sin(2.0 * std::numbers::pi * phase_)) : 0.0f;
            phase_ += hz_ / t.sample_rate;
            phase_ -= std::floor(phase_);
            out[0][i] = v;
            out[1][i] = v;
        }
    }

private:
    double hz_ = 440.0;
    double phase_ = 0.0;
    bool on_ = false;
};

class TestFactory final : public engine::PluginFactory {
public:
    int created = 0;
    bool gain_allocates = false;
    std::shared_ptr<engine::PluginInstance> create(const model::PluginRef& ref, double) override {
        ++created;
        std::unique_ptr<engine::PluginProcessor> p;
        if (ref.format == "TEST" && ref.id == "GAIN") {
            auto g = std::make_unique<GainPlugin>();
            g->allocate = gain_allocates;
            p = std::move(g);
        } else if (ref.format == "TEST" && ref.id == "SINE") {
            p = std::make_unique<SinePlugin>();
        }
        return std::make_shared<engine::PluginInstance>(ref, std::move(p)); // unknown id: placeholder
    }
};

model::PluginRef ref(std::uint32_t uid, const char* id) {
    model::PluginRef r;
    r.uid = uid;
    r.format = "TEST";
    r.id = id;
    r.name = id;
    return r;
}

std::vector<float> render(engine::Engine& e, std::size_t frames) {
    std::vector<float> out(frames * 2);
    for (std::size_t pos = 0; pos < frames; pos += 256) {
        e.render_offline(out.data() + pos * 2, static_cast<std::uint32_t>(std::min<std::size_t>(256, frames - pos)), 2);
    }
    return out;
}

float peak(const std::vector<float>& v, std::size_t from = 0) {
    float p = 0.0f;
    for (std::size_t i = from; i < v.size(); ++i) {
        p = std::max(p, std::fabs(v[i]));
    }
    return p;
}

double crossings_hz(const std::vector<float>& v, std::size_t from, std::size_t to) {
    int n = 0;
    for (std::size_t i = from + 1; i < to; ++i) {
        n += (v[(i - 1) * 2] < 0.0f && v[i * 2] >= 0.0f) ? 1 : 0;
    }
    return n * static_cast<double>(kRate) / static_cast<double>(to - from);
}

// A test tone on track 1 through `doc`'s mixer.
std::vector<float> tone_through(const model::Document& doc, TestFactory& f) {
    engine::SnapshotBuilder b;
    b.set_plugin_factory(&f);
    engine::Engine e;
    e.prepare(kRate, 2);
    e.publish(b.build(doc, kRate));
    e.send(engine::EngineCommand::note_on(engine::TestWave::Sine, 69, 1.0f));
    return render(e, kRate / 4);
}

} // namespace

TEST_CASE("a PLUGIN insert runs the track through the plugin", "[plugin][engine]") {
    TestFactory f;
    model::Document dry;
    const float level = peak(tone_through(dry, f), kRate / 20);
    REQUIRE(level > 0.1f);

    model::Document doc;
    doc.plugins = {ref(7, "GAIN")};
    doc.song.tracks[0].inserts[0] = model::make_fx(model::FxType::Plugin);
    doc.song.tracks[0].inserts[0].plugin = 7;
    CHECK(peak(tone_through(doc, f), kRate / 20) == Approx(level * 0.5f).margin(1e-4));

    // Parameter changes reach the plugin at the next block.
    engine::SnapshotBuilder b;
    b.set_plugin_factory(&f);
    engine::Engine e;
    e.prepare(kRate, 2);
    auto snap = b.build(doc, kRate);
    auto* fx = static_cast<engine::PluginFx*>(snap->fx.tracks[0][0]);
    REQUIRE(fx);
    e.publish(std::move(snap));
    e.send(engine::EngineCommand::note_on(engine::TestWave::Sine, 69, 1.0f));
    render(e, kRate / 10);
    REQUIRE(fx->instance()->post_param(0, 1.0));
    CHECK(peak(render(e, kRate / 10)) == Approx(level).margin(1e-3));
}

TEST_CASE("an instrument plugin plays live MIDI and stops on note-off and PANIC", "[plugin][engine]") {
    TestFactory f;
    model::Document doc;
    doc.plugins = {ref(3, "SINE")};
    doc.instruments[0].kind = model::InstrumentKind::Plugin;
    doc.instruments[0].plugin = 3;
    engine::SnapshotBuilder b;
    b.set_plugin_factory(&f);
    engine::Engine e;
    e.prepare(kRate, 2);
    e.publish(b.build(doc, kRate));
    render(e, 256);

    e.send(engine::EngineCommand::midi_message(0x90, 57, 100, 0)); // A3, 220 Hz
    auto out = render(e, kRate / 2);
    CHECK(crossings_hz(out, kRate / 20, kRate / 2) == Approx(220.0).margin(3.0));
    CHECK(e.read_meters().voices == 0); // the plugin plays, not the voice pool
    CHECK(e.read_midi_meters().held_note(57));

    e.send(engine::EngineCommand::midi_message(0x80, 57, 0, 0));
    render(e, 512);
    CHECK(peak(render(e, 1024)) == 0.0f);

    e.send(engine::EngineCommand::midi_message(0x90, 69, 100, 0));
    CHECK(peak(render(e, 2048)) > 0.1f);
    e.send(engine::EngineCommand::panic());
    render(e, 512);
    CHECK(peak(render(e, 1024)) == 0.0f);
}

TEST_CASE("plugin instances live across builds; a missing plugin is a placeholder", "[plugin][engine]") {
    TestFactory f;
    model::Document doc;
    doc.plugins = {ref(1, "GAIN"), ref(2, "SINE")};
    doc.song.tracks[0].inserts[0] = model::make_fx(model::FxType::Plugin);
    doc.song.tracks[0].inserts[0].plugin = 1;
    doc.song.tracks[1].inserts[1] = doc.song.tracks[0].inserts[0]; // the same instance in two slots
    doc.instruments[4].kind = model::InstrumentKind::Plugin;
    doc.instruments[4].plugin = 2;
    engine::SnapshotBuilder b;
    b.set_plugin_factory(&f);
    auto first = b.build(doc, kRate);
    CHECK(f.created == 2);
    doc.song.tracks[3].volume_db = -6.0f; // an unrelated edit
    auto second = b.build(doc, kRate);
    CHECK(f.created == 2); // kept: the plugins keep their live state
    CHECK(second->instruments[4].plugin == first->instruments[4].plugin);
    CHECK(b.build(doc, 44100)->instruments[4].plugin != first->instruments[4].plugin); // new rate: new instance

    // Not installed: an effect passes its input, an instrument stays silent; the reference is kept.
    model::Document missing;
    missing.plugins = {ref(9, "NOT INSTALLED")};
    missing.song.tracks[0].inserts[0] = model::make_fx(model::FxType::Plugin);
    missing.song.tracks[0].inserts[0].plugin = 9;
    model::Document dry;
    CHECK(peak(tone_through(missing, f)) == Approx(peak(tone_through(dry, f))).margin(1e-6));
    auto snap = b.build(missing, kRate);
    CHECK_FALSE(static_cast<engine::PluginFx*>(snap->fx.tracks[0][0])->instance()->loaded());

    // No factory (headless renders before M10's host): plugins are left out, nothing crashes.
    engine::SnapshotBuilder none;
    CHECK(none.build(doc, kRate)->fx.tracks[0][0] == nullptr);
    CHECK(none.build(doc, kRate)->instruments[4].plugin == nullptr);
}

TEST_CASE("a plugin's allocations on the audio thread are counted, not violations", "[plugin][realtime]") {
    TestFactory f;
    f.gain_allocates = true;
    model::Document doc;
    doc.plugins = {ref(1, "GAIN")};
    doc.song.tracks[0].inserts[0] = model::make_fx(model::FxType::Plugin);
    doc.song.tracks[0].inserts[0].plugin = 1;
    engine::SnapshotBuilder b;
    b.set_plugin_factory(&f);
    engine::Engine e;
    e.prepare(kRate, 2);
    auto snap = b.build(doc, kRate);
    auto* fx = static_cast<engine::PluginFx*>(snap->fx.tracks[0][0]);
    e.publish(std::move(snap));
    const auto before = rt::violations();
    render(e, 4096); // the guard aborts on a violation: reaching the checks means none happened
    CHECK(rt::violations() == before);
    if (rt::guard_enabled()) {
        CHECK(fx->instance()->foreign_allocations() >= 2 * 4096 / 256); // allocation + deallocation per block
    }
}

TEST_CASE("projects keep plugin references and their state (schemaVersion 7)", "[plugin][project]") {
    model::Document doc;
    model::PluginRef synth = ref(5, "SINE");
    synth.vendor = "PHOSPHOR";
    synth.version = "1.0";
    synth.state = std::make_shared<const std::vector<std::uint8_t>>(std::vector<std::uint8_t>{0, 1, 2, 255, 128});
    doc.plugins = {synth, ref(6, "GAIN")};
    doc.instruments[2].kind = model::InstrumentKind::Plugin;
    doc.instruments[2].plugin = 5;
    doc.song.master_fx[1] = model::make_fx(model::FxType::Plugin);
    doc.song.master_fx[1].plugin = 6;

    const auto dir = std::filesystem::temp_directory_path() / "phosphor_plugin_project.phosphor";
    std::filesystem::remove_all(dir);
    std::string error;
    REQUIRE(io::save_project(dir, doc, &error));
    CHECK(std::filesystem::exists(dir / "plugins" / "5.state"));
    CHECK_FALSE(std::filesystem::exists(dir / "plugins" / "6.state")); // no state yet: no file
    const auto loaded = io::load_project(dir, kRate, &error);
    REQUIRE(loaded);
    REQUIRE(loaded->plugins.size() == 2);
    CHECK(loaded->plugins[0].id == "SINE");
    CHECK(loaded->plugins[0].vendor == "PHOSPHOR");
    REQUIRE(loaded->plugins[0].state);
    CHECK(*loaded->plugins[0].state == *synth.state);
    CHECK_FALSE(loaded->plugins[1].state);
    CHECK(loaded->instruments[2].kind == model::InstrumentKind::Plugin);
    CHECK(loaded->instruments[2].plugin == 5);
    CHECK(loaded->song.master_fx[1].type == model::FxType::Plugin);
    CHECK(loaded->song.master_fx[1].plugin == 6);
    std::filesystem::remove_all(dir);
}
