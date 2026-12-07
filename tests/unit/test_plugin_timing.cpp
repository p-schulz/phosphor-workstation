// Instrument plugins and the sequencer (M10 P2): notes and CC lanes reach the plugin at their frame
// offsets inside whole blocks (the engine does not split a plugin's block at events), with the
// sequencer's tempo, position and signature.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <memory>
#include <vector>

#include "engine/engine.h"
#include "engine/plugin.h"
#include "engine/snapshot_builder.h"
#include "model/workspace.h"

using namespace phos;
using Catch::Approx;

namespace {

constexpr std::uint32_t kRate = 48000;
constexpr std::uint32_t kBlock = 512;

// Records what the engine hands it: block sizes, events at absolute frames, transports.
class Recorder final : public engine::PluginProcessor {
public:
    struct Event {
        std::uint64_t frame;
        std::uint8_t status, data1, data2;
    };
    std::vector<std::uint32_t> blocks;
    std::vector<Event> events;
    std::vector<engine::PluginTransport> transports;
    std::uint64_t frame = 0;

    void process(const float* const*, float* const* out, std::uint32_t frames, std::span<const engine::PluginEvent> evs,
                 std::span<const engine::PluginParam>, const engine::PluginTransport& t) noexcept override {
        blocks.push_back(frames); // the test reserves enough: no allocation on the audio thread
        transports.push_back(t);
        for (const auto& e : evs) {
            events.push_back({frame + e.offset, e.status, e.data1, e.data2});
        }
        std::fill_n(out[0], frames, 0.0f);
        std::fill_n(out[1], frames, 0.0f);
        frame += frames;
    }
};

class RecorderFactory final : public engine::PluginFactory {
public:
    Recorder* last = nullptr;
    std::shared_ptr<engine::PluginInstance> create(const model::PluginRef& ref, double) override {
        auto r = std::make_unique<Recorder>();
        r->blocks.reserve(4096);
        r->events.reserve(4096);
        r->transports.reserve(4096);
        last = r.get();
        return std::make_shared<engine::PluginInstance>(ref, std::move(r));
    }
};

struct Rig {
    RecorderFactory factory;
    engine::SnapshotBuilder builder;
    engine::Engine eng;
    model::Document doc;
    Rig() {
        builder.set_plugin_factory(&factory);
        eng.prepare(kRate, 2);
        model::PluginRef ref;
        ref.uid = 1;
        ref.format = "TEST";
        ref.id = "REC";
        doc.plugins = {ref};
        doc.instruments[0].kind = model::InstrumentKind::Plugin;
        doc.instruments[0].plugin = 1;
        doc.song.metronome = model::MetronomeMode::Off;
        doc.song.sections[0].bpm10 = 1200; // a tick is 25 frames
    }
    void publish() { eng.publish(builder.build(doc, kRate)); }
    void render(std::size_t frames) {
        std::vector<float> out(kBlock * 2);
        for (std::size_t pos = 0; pos < frames; pos += kBlock) {
            eng.render_offline(out.data(), kBlock, 2);
        }
    }
    std::vector<Recorder::Event> with(std::uint8_t status) const {
        std::vector<Recorder::Event> v;
        for (const auto& e : factory.last->events) {
            if (e.status == status) {
                v.push_back(e);
            }
        }
        return v;
    }
};

} // namespace

TEST_CASE("sequencer notes reach an instrument plugin at their frames, in whole blocks", "[plugin][engine]") {
    Rig rig;
    auto& lane = rig.doc.song.patterns[0].lanes[0];
    model::insert_note(lane, model::Note{0, 240, 60, 100});  // frames 0 .. 6000 after the start
    model::insert_note(lane, model::Note{250, 30, 62, 90});  // 6250 .. 7000: not on a block boundary
    model::insert_note(lane, model::Note{251, 30, 64, 80});  // 25 frames later, in the same block
    model::insert_note(lane, model::Note{960, 240, 67, 70}); // 24000
    rig.publish();
    rig.render(kBlock);
    rig.eng.send(engine::EngineCommand::transport(engine::TransportAction::Play));
    rig.render(kRate);

    const Recorder& r = *rig.factory.last;
    for (const auto n : r.blocks) {
        REQUIRE(n == kBlock); // never split at the notes
    }
    const auto on = rig.with(0x90);
    REQUIRE(on.size() == 4);
    const std::uint64_t f0 = on[0].frame;
    CHECK(on[1].frame == f0 + 6250);
    CHECK(on[2].frame == f0 + 6275);
    CHECK(on[3].frame == f0 + 24000);
    CHECK(on[2].data1 == 64);
    CHECK(on[2].data2 == 80);
    const auto off = rig.with(0x80);
    REQUIRE(off.size() >= 3);
    CHECK(off[0].frame == f0 + 6000);
    CHECK(off[1].frame == f0 + 7000);
    CHECK(off[2].frame == f0 + 7025);

    // The transport: playing, 120 BPM, 4/4, the position in quarter notes from the pattern start.
    bool checked = false;
    std::uint64_t block_start = 0;
    for (std::size_t i = 0; i < r.transports.size(); block_start += r.blocks[i], ++i) {
        const auto& t = r.transports[i];
        if (block_start < f0 + 30000 || block_start > f0 + 40000) {
            continue;
        }
        REQUIRE(t.playing);
        REQUIRE(t.position_valid);
        CHECK(t.bpm == 120.0);
        CHECK(t.sig_num == 4);
        CHECK(t.sig_den == 4);
        const double ppq = static_cast<double>(block_start - f0) / 24000.0;
        CHECK(t.ppq == Approx(std::fmod(ppq, 4.0)).margin(1.0 / model::kPpq)); // the 16-step pattern is one bar
        CHECK(t.bar_ppq == 0.0);
        checked = true;
    }
    CHECK(checked);
}

TEST_CASE("CC lanes of a plugin track play the plugin; volume, pan and expression stay the track's",
          "[plugin][engine]") {
    Rig rig;
    auto& p = rig.doc.song.patterns[0];
    auto& mod = p.lane_for(0, 1);
    mod.values.assign(static_cast<std::size_t>(p.steps), -1);
    mod.values[2] = 99; // step 2: 480 ticks = 12000 frames
    auto& vol = p.lane_for(0, model::kCcVolume);
    vol.values.assign(static_cast<std::size_t>(p.steps), -1);
    vol.values[0] = 100;
    model::insert_note(p.lanes[0], model::Note{0, 120, 60, 100});
    rig.publish();
    rig.render(kBlock);
    rig.eng.send(engine::EngineCommand::transport(engine::TransportAction::Play));
    rig.render(kRate / 2);

    const auto on = rig.with(0x90);
    REQUIRE(on.size() == 1);
    const auto cc = rig.with(0xB0);
    REQUIRE(cc.size() == 1);
    CHECK(cc[0].data1 == 1);
    CHECK(cc[0].data2 == 99);
    CHECK(cc[0].frame == on[0].frame + 12000);
}

TEST_CASE("live MIDI and STOP reach the current instrument plugin", "[plugin][engine]") {
    Rig rig;
    rig.publish();
    rig.render(kBlock);
    rig.eng.send(engine::EngineCommand::midi_message(0x90, 64, 100, 0));
    rig.eng.send(engine::EngineCommand::midi_message(0xE0, 0, 96, 0)); // pitch bend up
    rig.eng.send(engine::EngineCommand::midi_message(0xC0, 3, 0, 0));  // program 4
    rig.render(kBlock);
    CHECK(rig.with(0x90).size() == 1);
    CHECK(rig.with(0xE0).size() == 1);
    REQUIRE(rig.with(0xC0).size() == 1);
    CHECK(rig.with(0xC0)[0].data1 == 3);
    rig.eng.send(engine::EngineCommand::transport(engine::TransportAction::Stop));
    rig.render(kBlock);
    bool notes_off = false;
    for (const auto& e : rig.with(0xB0)) {
        notes_off = notes_off || e.data1 == 123;
    }
    CHECK(notes_off);
    CHECK_FALSE(rig.factory.last->transports.back().playing);
}
