// Page D: the TURN bar (command, keys, light pen) and the playhead trace.

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <vector>

#include "gfx/canvas.h"
#include "gfx/palette.h"
#include "model/wavetable.h"
#include "ui/layout.h"
#include "ui/render.h"
#include "ui/ui.h"

using namespace phos;
using namespace phos::ui;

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

InputEvent key(Key k, int mods = 0) {
    InputEvent e;
    e.type = InputEvent::Type::Key;
    e.key = k;
    e.mods = mods;
    return e;
}

// The waterfall area of Page D (page_waveform.cpp) and the empty margins around it.
constexpr gfx::Rect kArea{12, py(5), kCanvasW - 24, py(26) - py(5)};

struct Fixture {
    HeadlessContext ctx;
    Ui ui{ctx, fonts(), KeyMap::defaults(false)};
    gfx::Canvas canvas{kCanvasW, kCanvasH};

    explicit Fixture(int segments = 16) {
        model::Instrument inst = model::make_instrument(model::InstrumentKind::Wavetable, "TURN");
        inst.wavetable =
            std::make_shared<const model::WavetableData>(model::wavetable::resize(*inst.wavetable, segments));
        ctx.workspace().set_instrument(0, inst, "SETUP");
        REQUIRE(ui.execute("PD"));
    }

    void step(InputState& in) {
        ui.draw(canvas); // registers pen zones
        ui.update(in);
        ui.draw(canvas);
        in.begin_frame();
    }

    // A light-pen click on the cell (col, row).
    void click(int col, int row) {
        InputState in;
        in.pen_inside = true;
        in.pen_x = static_cast<float>(px(col) + 2);
        in.pen_y = static_cast<float>(py(row) + 6);
        step(in);
        in.pen_down = true;
        in.pen_pressed = true;
        step(in);
        in.pen_down = false;
        in.pen_released = true;
        in.pen_inside = false;
        step(in);
    }

    // The waterfall area's pixels after one frame.
    std::vector<std::uint8_t> area() {
        InputState in;
        step(in);
        std::vector<std::uint8_t> px;
        for (int y = kArea.y; y < kArea.y + kArea.h; ++y) {
            for (int x = kArea.x; x < kArea.x + kArea.w; ++x) {
                px.push_back(canvas.get(x, y));
            }
        }
        return px;
    }

    int count(gfx::Rect r, std::uint8_t ink) const {
        int n = 0;
        for (int y = r.y; y < r.y + r.h; ++y) {
            for (int x = r.x; x < r.x + r.w; ++x) {
                n += canvas.get(x, y) == ink ? 1 : 0;
            }
        }
        return n;
    }
};

} // namespace

TEST_CASE("Page D: TURN turns the waterfall and keeps it inside its area", "[ui][waveform]") {
    Fixture f;
    const auto front = f.area();
    REQUIRE(f.ui.execute("PD TURN 45"));
    const auto turned = f.area();
    CHECK(turned != front);
    REQUIRE(f.ui.execute("PD TURN -315")); // wraps to 45
    CHECK(f.area() == turned);
    REQUIRE(f.ui.execute("PD TURN"));
    CHECK(f.area() == front);
    CHECK_FALSE(f.ui.execute("PD TURN LEFT"));

    // Every format at every angle: nothing outside the area between the option bar and the info line.
    const gfx::Rect left{0, py(5), kArea.x, py(27) - py(5)};
    // The plain view's last point sits on column area.x + area.w (as it always has); turned views fit inside.
    const gfx::Rect right{kArea.x + kArea.w + 1, py(5), kCanvasW - kArea.x - kArea.w - 1, py(27) - py(5)};
    const gfx::Rect below{0, kArea.y + kArea.h, kCanvasW, py(27) - kArea.y - kArea.h};
    for (const int format : {0, 1, 2}) { // FORMAT A, B, C at columns 18, 20, 22 of row 3
        InputState in;
        f.click(18 + 2 * format, 3);
        for (int deg = -180; deg < 180; deg += 15) {
            REQUIRE(f.ui.execute("PD TURN " + std::to_string(deg)));
            f.step(in);
            INFO("FORMAT " << format << " TURN " << deg);
            CHECK(f.count(left, gfx::kInkBg) == left.w * left.h);
            CHECK(f.count(right, gfx::kInkBg) == right.w * right.h);
            CHECK(f.count(below, gfx::kInkBg) == below.w * below.h);
        }
    }
}

TEST_CASE("Page D: TURN follows keys and the light pen", "[ui][waveform]") {
    Fixture f;
    REQUIRE(f.ui.execute("PD TURN 33"));
    const auto at33 = f.area();
    REQUIRE(f.ui.execute("PD TURN 90"));
    const auto at90 = f.area();
    REQUIRE(f.ui.execute("PD TURN"));

    // Fields: FORMAT -> END SEG -> STEP -> TURN; Shift+Right is 30 degrees, Right 3.
    InputState in;
    in.events = {key(Key::Down), key(Key::Down), key(Key::Down), key(Key::Down), key(Key::Right, kModShift),
                 key(Key::Right)};
    f.step(in);
    CHECK(f.area() == at33);
    in.events = {key(Key::Enter)}; // ENTER on TURN faces front again
    f.step(in);
    REQUIRE(f.ui.execute("PD TURN 33"));
    CHECK(f.area() == at33);

    // Pen: press on the bar and drag to where +90 sits (three quarters across).
    const gfx::Rect bar = cells(6, 28, 49, 1);
    in.pen_inside = true;
    in.pen_down = true;
    in.pen_pressed = true;
    in.pen_x = static_cast<float>(bar.x + 10);
    in.pen_y = static_cast<float>(bar.y + bar.h / 2);
    f.step(in);
    in.pen_x = static_cast<float>(bar.x + 1) + 0.75f * static_cast<float>(bar.w - 3);
    f.step(in);
    in.pen_down = false;
    in.pen_released = true;
    f.step(in);
    CHECK(f.area() == at90);
    in.pen_x = static_cast<float>(bar.x + 10); // moving without the pen held changes nothing
    f.step(in);
    CHECK(f.area() == at90);
}

TEST_CASE("Page D: the playing slice is traced in the playhead ink", "[ui][waveform]") {
    Fixture f;
    f.area();
    CHECK(f.count(kArea, gfx::kInkCursor) == 0); // silent
    f.ctx.set_play_position(0.5f);
    f.area();
    const int traced = f.count(kArea, gfx::kInkCursor);
    CHECK(traced > 100); // one whole row across the area
    REQUIRE(f.ui.execute("PD TURN 120"));
    f.area();
    CHECK(f.count(kArea, gfx::kInkCursor) > 50); // still traced when turned
    // END SEG 32 shows slices 1..32 only: the middle of the sound is not among them.
    REQUIRE(f.ui.execute("PD TURN"));
    f.ctx.set_play_position(0.5f);
    f.click(34, 3); // END SEG 32
    f.area();
    CHECK(f.count(kArea, gfx::kInkCursor) == 0);
    f.ctx.set_play_position(0.1f);
    f.area();
    CHECK(f.count(kArea, gfx::kInkCursor) > 100);
    f.ctx.set_play_position(-1.0f);
    f.area();
    CHECK(f.count(kArea, gfx::kInkCursor) == 0);
}
