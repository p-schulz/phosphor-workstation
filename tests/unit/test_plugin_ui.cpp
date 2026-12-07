// Page X and the plugin commands (M10 P3) with the demo plugins of the headless context.

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "ui/render.h"
#include "ui/song_commands.h"
#include "ui/ui.h"

using namespace phos;
using namespace phos::ui;
using Catch::Approx;

namespace {

const Fonts& fonts() {
    static const Fonts f = [] {
        std::string error;
        auto loaded = load_fonts(PHOS_ASSET_DIR, &error);
        REQUIRE(loaded);
        return *loaded;
    }();
    return f;
}

struct Fixture {
    HeadlessContext ctx;
    Ui ui{ctx, fonts(), KeyMap::defaults(false)};
    const model::Document& doc() const { return ctx.workspace().doc(); }
    engine::PluginInstance* shown() { return ctx.plugin_instance(shown_plugin(ui)); }
    double value(const char* name) {
        for (const auto& p : shown()->processor()->params()) {
            if (p.name == name) {
                return shown()->processor()->param_value(p.id);
            }
        }
        FAIL("no parameter " << name);
        return -1.0;
    }
    void key(Key k, int mods = 0) {
        InputState in;
        InputEvent e;
        e.type = InputEvent::Type::Key;
        e.key = k;
        e.mods = mods;
        in.events.push_back(e);
        ui.update(in);
    }
};

} // namespace

TEST_CASE("PLUGIN loads an instrument plugin into the current instrument as one undo step", "[plugin][ui]") {
    Fixture f;
    REQUIRE(f.ui.execute("INST 3"));
    REQUIRE(f.ui.execute("PLUGIN demo synth"));
    CHECK(f.ui.message_text() == "INSTRUMENT 03: DEMO SYNTH");
    const auto& inst = f.doc().instruments[2];
    CHECK(inst.kind == model::InstrumentKind::Plugin);
    REQUIRE(f.doc().plugins.size() == 1);
    CHECK(inst.plugin == f.doc().plugins[0].uid);
    CHECK(f.doc().plugins[0].format == "DEMO");
    CHECK(f.doc().plugins[0].name == "DEMO SYNTH");
    CHECK(f.ui.current_page_id() != "X"); // loading does not change the page

    // Another plugin replaces it; the reference no one uses any more goes.
    REQUIRE(f.ui.execute("PLUGIN PIANO")); // a unique part of the name is enough
    REQUIRE(f.doc().plugins.size() == 1);
    CHECK(f.doc().plugins[0].name == "DEMO PIANO");
    REQUIRE(f.ui.execute("UNDO"));
    REQUIRE(f.doc().plugins.size() == 1);
    CHECK(f.doc().plugins[0].name == "DEMO SYNTH");
    REQUIRE(f.ui.execute("UNDO"));
    CHECK(f.doc().plugins.empty());
    CHECK(f.doc().instruments[2].kind != model::InstrumentKind::Plugin);

    CHECK_FALSE(f.ui.execute("PLUGIN DEMO")); // two instruments match
    CHECK(f.ui.message_text().find("MATCH") != std::string::npos);
    CHECK_FALSE(f.ui.execute("PLUGIN DELAY")); // an effect
    CHECK(f.ui.message_text().find("FX 1|2|M1|M2|RA|RB PLUGIN") != std::string::npos);
    CHECK_FALSE(f.ui.execute("PLUGIN NOSUCH"));
}

TEST_CASE("FX <slot> PLUGIN puts an effect plugin into a slot", "[plugin][ui]") {
    Fixture f;
    REQUIRE(f.ui.execute("TRACK 2"));
    REQUIRE(f.ui.execute("FX 2 PLUGIN DEMO DELAY"));
    CHECK(f.ui.message_text() == "TRACK 2 INSERT 2: DEMO DELAY");
    const auto& slot = f.doc().song.tracks[1].inserts[1];
    CHECK(slot.type == model::FxType::Plugin);
    REQUIRE(f.doc().plugins.size() == 1);
    CHECK(slot.plugin == f.doc().plugins[0].uid);
    CHECK(plugin_place(f.doc(), slot.plugin) == "TRACK 2 INSERT 2");
    REQUIRE(f.ui.execute("FX RB PLUGIN REVERB"));
    CHECK(f.doc().song.returns[1].type == model::FxType::Plugin);
    CHECK(f.doc().plugins.size() == 2);
    CHECK_FALSE(f.ui.execute("FX 1 PLUGIN DEMO SYNTH")); // an instrument
    // Another plugin in the slot frees the reference of the one before.
    REQUIRE(f.ui.execute("FX 2 PLUGIN EQ"));
    CHECK(f.doc().plugins.size() == 2);
}

TEST_CASE("PLUGIN PARAM sets parameters by number or name, lists by entry", "[plugin][ui]") {
    Fixture f;
    REQUIRE(f.ui.execute("PLUGIN DEMO SYNTH"));
    REQUIRE(f.ui.execute("PLUGIN PARAM CUTOFF 25"));
    CHECK(f.value("CUTOFF") == Approx(0.25));
    CHECK(f.ui.message_text().rfind("CUTOFF ", 0) == 0);
    REQUIRE(f.ui.execute("PLUGIN PARAM 1 triangle"));
    CHECK(f.value("OSC 1 WAVE") == Approx(2.0 / 3.0));
    CHECK(f.ui.message_text() == "OSC 1 WAVE TRIANGLE");
    REQUIRE(f.ui.execute("PLUGIN PARAM OSC 1 WAVE 100") == false); // the name ends at the first word
    CHECK_FALSE(f.ui.execute("PLUGIN PARAM 99 50"));
    CHECK(f.ctx.workspace().modified()); // the project needs saving, though undo has no step for it
}

TEST_CASE("Page X edits the shown plugin's parameters and learns a controller for one", "[plugin][ui][learn]") {
    Fixture f;
    REQUIRE(f.ui.execute("PLUGIN DEMO SYNTH"));
    REQUIRE(f.ui.execute("FX 1 PLUGIN DEMO DELAY"));
    REQUIRE(f.ui.execute("PLUGIN PREV")); // back to the synth
    REQUIRE(f.ui.go_to_page("X"));
    REQUIRE(f.ui.show_view("PARAMS"));
    f.ui.set_focus(Focus::Fields);
    f.key(Key::Down); // OSC 1 TUNE (48 steps)
    const double tune = f.value("OSC 1 TUNE");
    f.key(Key::Right);
    CHECK(f.value("OSC 1 TUNE") == Approx(tune + 1.0 / 48.0));
    f.key(Key::PageDown); // parameters 17..20, focus stays on the second row
    f.key(Key::Up);       // CHORUS (17)
    f.key(Key::Right);
    CHECK(f.value("CHORUS") == Approx(0.26));

    // L learns the focused parameter; the controller then drives it from any page.
    InputState in;
    InputEvent l;
    l.type = InputEvent::Type::Text;
    l.ch = 'L';
    in.events.push_back(l);
    f.ui.update(in);
    REQUIRE(f.ui.learn().active());
    f.ui.on_cc(0, 21, 10);
    REQUIRE(f.ctx.midi_config().mappings.size() == 1);
    CHECK(f.ctx.midi_config().mappings[0].page == "X");
    REQUIRE(f.ui.go_to_page("R"));
    f.ui.on_cc(0, 21, 127);
    REQUIRE(f.ui.execute("PLUGIN PREV")); // even while Page X would show another plugin
    REQUIRE(f.ui.execute("PLUGIN NEXT"));
    REQUIRE(f.ui.go_to_page("X"));
    CHECK(f.value("CHORUS") == Approx(1.0));
}

TEST_CASE("Page X browser loads instruments and effects", "[plugin][ui]") {
    Fixture f;
    REQUIRE(f.ui.execute("PLUGINS"));
    CHECK(f.ui.current_page_id() == "X");
    CHECK(f.ui.message_text() == "5 PLUGINS (2 INSTRUMENTS, 3 EFFECTS), DEMO");
    f.ui.set_focus(Focus::Fields);
    f.key(Key::Down); // DEMO SYNTH
    f.key(Key::Enter);
    CHECK(f.doc().current_instrument().kind == model::InstrumentKind::Plugin);
    CHECK(f.doc().plugins.at(0).name == "DEMO SYNTH");
    REQUIRE(f.ui.show_view("BROWSE"));
    f.key(Key::Down);  // DEMO DELAY
    f.key(Key::Right); // effects into INS 2
    f.key(Key::Enter);
    CHECK(f.doc().song.tracks[0].inserts[1].type == model::FxType::Plugin);
}
