#include <catch2/catch_test_macros.hpp>

#include <string>

#include "gfx/canvas.h"
#include "ui/layout.h"
#include "ui/render.h"
#include "ui/side_keys.h"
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

constexpr int kSide = 80; // strip width in canvas pixels, as on a 16:9 screen

struct Fixture {
    HeadlessContext ctx;
    Ui ui{ctx, fonts(), KeyMap::defaults(false)};
    gfx::Canvas canvas{kCanvasW, kCanvasH};
    InputState in;
    double t = 10.0;

    Fixture() { ui.set_side_width(kSide); }

    void frame() {
        in.time_s = t;
        ui.draw(canvas);
        ui.update(in);
        in.begin_frame();
        t += 1.0 / 60.0;
    }
    // Pen at the centre of a side key: press, then release on the next frame.
    void tap(SideKey k) {
        const gfx::Rect r = ui.side_keys().key_rect(k);
        in.pen_inside = true;
        in.pen_x = static_cast<float>(r.x + r.w / 2);
        in.pen_y = static_cast<float>(r.y + r.h / 2);
        in.pen_down = true;
        in.pen_pressed = true;
        frame();
        in.pen_down = false;
        in.pen_released = true;
        frame();
    }
};

} // namespace

TEST_CASE("Side keys sit in the strips, five per edge", "[ui][sidekeys]") {
    Fixture f;
    const SideKeys& s = f.ui.side_keys();
    for (int k = 0; k < kSideKeyCount; ++k) {
        const gfx::Rect r = s.key_rect(static_cast<SideKey>(k));
        INFO(k);
        if (k < kSideKeysPerEdge) {
            CHECK(r.x >= -kSide);
            CHECK(r.x + r.w <= 0);
        } else {
            CHECK(r.x >= kCanvasW);
            CHECK(r.x + r.w <= kCanvasW + kSide);
        }
        CHECK(r.h >= 60); // finger-sized on a 7" panel (720 px high: ~110 px per key)
        CHECK(s.key_at(static_cast<float>(r.x + 2), static_cast<float>(r.y + 2)) == k);
    }
    CHECK(s.key_at(100.0f, 100.0f) == -1); // the canvas itself
}

TEST_CASE("Left edge: INDEX, PAGE < / >, BACK", "[ui][sidekeys]") {
    Fixture f;
    REQUIRE(f.ui.execute("P1"));
    f.tap(SideKey::PageNext);
    CHECK(f.ui.current_page_id() == "2");
    f.tap(SideKey::PageNext);
    CHECK(f.ui.current_page_id() == "3");
    f.tap(SideKey::PagePrev);
    CHECK(f.ui.current_page_id() == "2");
    f.tap(SideKey::Index);
    CHECK(f.ui.current_page_id() == "1");
    f.tap(SideKey::PagePrev); // wraps to the last page (HELP)
    CHECK(f.ui.current_page_id() == "H");
    f.tap(SideKey::Back);
    CHECK(f.ui.current_page_id() == "1");
}

TEST_CASE("Right edge: arrows move the focus, + / - change the value", "[ui][sidekeys]") {
    Fixture f;
    REQUIRE(f.ui.execute("PR"));
    const bool follow = f.ctx.follow();
    f.tap(SideKey::Up); // on the command line: no history recall
    CHECK(f.ui.focus() == Focus::Command);
    CHECK(f.ui.command_line().empty());
    f.tap(SideKey::Down); // into the fields (the grid)
    CHECK(f.ui.focus() == Focus::Fields);
    f.tap(SideKey::Up); // grid, track 1 -> FOLLOW
    f.tap(SideKey::Plus);
    CHECK(f.ctx.follow() == !follow);
    f.tap(SideKey::Minus);
    CHECK(f.ctx.follow() == follow);
    CHECK(f.ui.command_line().empty()); // never typed into the command line
    f.tap(SideKey::Escape);
    CHECK(f.ui.focus() == Focus::Command);
}

TEST_CASE("+ falls back to RIGHT on pages that change values with the arrows", "[ui][sidekeys]") {
    Fixture f;
    REQUIRE(f.ui.execute("PD"));
    gfx::Canvas before(kCanvasW, kCanvasH);
    f.ui.draw(before);
    f.tap(SideKey::Plus); // FORMAT A -> B
    gfx::Canvas after(kCanvasW, kCanvasH);
    f.ui.draw(after);
    CHECK(f.ui.command_line().empty());
    CHECK(std::vector<std::uint8_t>(before.pixels().begin(), before.pixels().end()) !=
          std::vector<std::uint8_t>(after.pixels().begin(), after.pixels().end()));
}

TEST_CASE("Held arrows and + / - repeat; page keys do not", "[ui][sidekeys]") {
    Fixture f;
    REQUIRE(f.ui.execute("PR"));
    f.tap(SideKey::Down);
    f.tap(SideKey::Up); // FOLLOW
    const bool follow = f.ctx.follow();
    const gfx::Rect r = f.ui.side_keys().key_rect(SideKey::Plus);
    f.in.pen_inside = true;
    f.in.pen_x = static_cast<float>(r.x + 5);
    f.in.pen_y = static_cast<float>(r.y + 5);
    f.in.pen_down = true;
    f.in.pen_pressed = true;
    f.frame(); // first press: toggles
    CHECK(f.ctx.follow() == !follow);
    CHECK(f.ui.side_keys().held() == static_cast<int>(SideKey::Plus));
    int toggles = 1;
    bool last = f.ctx.follow();
    for (int i = 0; i < 60; ++i) { // one second held: 0.4 s delay, then 12 per second
        f.frame();
        if (f.ctx.follow() != last) {
            ++toggles;
            last = f.ctx.follow();
        }
    }
    CHECK(toggles >= 7);
    CHECK(toggles <= 9);
    f.in.pen_down = false;
    f.frame();
    CHECK(f.ui.side_keys().held() == -1);

    REQUIRE(f.ui.execute("P1"));
    const gfx::Rect n = f.ui.side_keys().key_rect(SideKey::PageNext);
    f.in.pen_x = static_cast<float>(n.x + 5);
    f.in.pen_y = static_cast<float>(n.y + 5);
    f.in.pen_down = true;
    f.in.pen_pressed = true;
    for (int i = 0; i < 60; ++i) {
        f.frame();
    }
    CHECK(f.ui.current_page_id() == "2"); // one step, no repeat
}

TEST_CASE("Side keys draw into the strips only", "[ui][sidekeys]") {
    Fixture f;
    gfx::Canvas screen(kCanvasW + 2 * kSide, kCanvasH);
    f.ui.draw_side_keys(screen);
    int left = 0;
    int right = 0;
    int middle = 0;
    for (int y = 0; y < kCanvasH; ++y) {
        for (int x = 0; x < screen.width(); ++x) {
            if (screen.get(x, y) == gfx::kInkBg) {
                continue;
            }
            (x < kSide ? left : x >= kSide + kCanvasW ? right : middle)++;
        }
    }
    CHECK(left > 500);
    CHECK(right > 500);
    CHECK(middle == 0);
    f.ui.set_side_width(0);
    gfx::Canvas none(kCanvasW, kCanvasH);
    f.ui.draw_side_keys(none);
    CHECK(none.get(10, 10) == gfx::kInkBg);
}
