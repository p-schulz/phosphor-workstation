#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>

#include "ui/midi_learn.h"
#include "ui/render.h"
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
    const model::SamplerParams& params() const { return ctx.workspace().doc().current_instrument().sampler; }
    const std::vector<MidiMapping>& maps() const { return ctx.midi_config().mappings; }
};

InputEvent text(char c) {
    InputEvent e;
    e.type = InputEvent::Type::Text;
    e.ch = c;
    return e;
}

} // namespace

TEST_CASE("controller values decode per mode", "[midi][learn]") {
    CHECK(decode_cc(CcMode::Absolute, 0).unit == 0.0f);
    CHECK(decode_cc(CcMode::Absolute, 127).unit == 1.0f);
    CHECK_FALSE(decode_cc(CcMode::Absolute, 64).relative);
    // REL: 64 + n (the controls board); REL2: two's complement.
    CHECK(decode_cc(CcMode::Relative, 65).steps == 1);
    CHECK(decode_cc(CcMode::Relative, 61).steps == -3);
    CHECK(decode_cc(CcMode::Relative2, 1).steps == 1);
    CHECK(decode_cc(CcMode::Relative2, 127).steps == -1);
    CHECK(decode_cc(CcMode::Relative2, 120).steps == -8);

    CHECK(unit_value(0.5f, 20.0f, 20000.0f, true) == Approx(632.456f).margin(0.01f)); // log: geometric mean
    CHECK(unit_value(0.5f, -60.0f, 12.0f, false, 0.5f) == -24.0f);                    // linear, on the step grid
    CHECK(unit_index(0.0f, 3) == 0);
    CHECK(unit_index(0.5f, 3) == 1);
    CHECK(unit_index(1.0f, 3) == 2);
}

TEST_CASE("MIDI learn binds the next controller to the focused field", "[midi][learn]") {
    Fixture f;
    REQUIRE(f.ui.go_to_page("7"));
    f.ui.set_focus(Focus::Fields); // VOLUME DB has focus first

    // L in field focus starts learning; the next controller is bound to the field.
    InputState in;
    in.events.push_back(text('L'));
    f.ui.update(in);
    REQUIRE(f.ui.learn().active());
    CHECK(f.ui.message_text().find("VOLUME DB") != std::string::npos);
    f.ui.on_cc(0, 74, 30);
    CHECK_FALSE(f.ui.learn().active());
    REQUIRE(f.maps().size() == 1);
    CHECK(f.maps()[0].cc == 74);
    CHECK(f.maps()[0].channel == 0);
    CHECK(f.maps()[0].page == "7");
    CHECK(f.maps()[0].field == "VOLUME DB");

    // Absolute: 0..127 across -60..+12 dB, on any page.
    REQUIRE(f.ui.go_to_page("R"));
    f.ui.on_cc(0, 74, 127);
    CHECK(f.params().volume_db == 12.0f);
    f.ui.on_cc(0, 74, 0);
    CHECK(f.params().volume_db == -60.0f);
    CHECK(f.ui.message_text() == "VOLUME DB -60.0");
    f.ui.on_cc(1, 74, 127); // another channel: not this mapping
    CHECK(f.params().volume_db == -60.0f);

    // As an encoder (REL): steps of the field (0.5 dB).
    REQUIRE(f.ui.execute("MAP 1 REL"));
    f.ui.on_cc(0, 74, 66);
    CHECK(f.params().volume_db == -59.0f);
    f.ui.on_cc(0, 74, 63);
    CHECK(f.params().volume_db == -59.5f);

    // Learning the same controller again moves it to the new field and keeps its mode.
    REQUIRE(f.ui.go_to_page("7"));
    REQUIRE(f.ui.execute("LEARN"));
    f.ui.on_cc(0, 74, 64);
    CHECK(f.maps().size() == 1);
    CHECK(f.maps()[0].mode == CcMode::Relative);

    REQUIRE(f.ui.execute("MAP CLEAR 1"));
    CHECK(f.maps().empty());
    f.ui.on_cc(0, 74, 127);
    CHECK(f.params().volume_db == -59.5f);
}

TEST_CASE("MIDI learn binds a button to a command", "[midi][learn]") {
    Fixture f;
    REQUIRE(f.ui.execute("LEARN P5"));
    CHECK(f.ui.learn().active());
    f.ui.on_cc(15, 20, 127); // the press that is learned does not run it yet
    REQUIRE(f.maps().size() == 1);
    CHECK(f.maps()[0].command == "P5");
    CHECK(f.ui.current_page_id() == "1");

    f.ui.on_cc(15, 20, 0); // release
    CHECK(f.ui.current_page_id() == "1");
    f.ui.on_cc(15, 20, 127); // press: runs
    CHECK(f.ui.current_page_id() == "5");
    REQUIRE(f.ui.go_to_page("1"));
    f.ui.on_cc(15, 20, 100); // held (no new rise): nothing
    CHECK(f.ui.current_page_id() == "1");

    CHECK_FALSE(f.ui.execute("LEARN NONSENSE"));
    CHECK_FALSE(f.ui.learn().active());
    REQUIRE(f.ui.execute("LEARN TEMPO 140"));
    REQUIRE(f.ui.execute("LEARN CANCEL"));
    CHECK_FALSE(f.ui.learn().active());

    // Nothing learnable focused: a clear error, no learning.
    REQUIRE(f.ui.go_to_page("1"));
    CHECK_FALSE(f.ui.execute("LEARN"));
    CHECK_FALSE(f.ui.learn().active());
}

TEST_CASE("learned controllers drive synth, mixer, loop and composer fields", "[midi][learn]") {
    Fixture f;
    auto apply = [&](const char* page, std::array<int, 4> at, ControlValue v) {
        Page* p = f.ui.find_page(page);
        REQUIRE(p);
        return p->learn_apply(f.ui, LearnTarget{"T", at}, v);
    };
    ControlValue mid;
    mid.unit = 0.5f;
    ControlValue top;
    top.unit = 1.0f;
    ControlValue up2;
    up2.relative = true;
    up2.steps = 2;
    const model::Document& doc = f.ctx.workspace().doc();

    // Page 5, SYNTH: the LFO rate knob is logarithmic (0.05..30 Hz: the middle is ~1.22 Hz).
    REQUIRE(f.ui.execute("KIND SYNTH"));
    REQUIRE(apply("5", {0, 12, 0, 0}, mid));
    CHECK(doc.current_instrument().synth.lfo_rate_hz == Approx(1.2247f).margin(0.001f));
    CHECK_FALSE(apply("5", {1, 0, 1, 0}, mid)); // a drum-pad target does nothing on a SYNTH

    // Page M: track 1 volume (-60..+6 dB), then two encoder steps of 0.5 dB down from the top.
    REQUIRE(apply("M", {0, 0, 0, 0}, top));
    CHECK(doc.song.tracks[0].volume_db == 6.0f);
    ControlValue down2 = up2;
    down2.steps = -2;
    const auto text = apply("M", {0, 0, 0, 0}, down2);
    REQUIRE(text);
    CHECK(*text == "TRACK 1 VOLUME 5.0 DB");

    // Page L: VAPOR 0..100.
    REQUIRE(apply("L", {2, 0, 0, 0}, top));
    CHECK(doc.song.vapor == model::kVaporMax);

    // Page R: tempo 40..240 BPM; swing steps.
    REQUIRE(apply("R", {4, 0, 0, 0}, mid));
    CHECK(doc.song.sections[static_cast<std::size_t>(doc.song.current_section)].bpm10 == 1400);
    const int swing = doc.song.swing;
    REQUIRE(apply("R", {6, 0, 0, 0}, up2));
    CHECK(doc.song.swing == std::min(75, swing + 2));

    // Every change is undoable.
    REQUIRE(f.ui.execute("UNDO"));
    CHECK(doc.song.swing == swing);
}
