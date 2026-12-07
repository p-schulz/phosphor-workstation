#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include "gfx/viewport.h"

using namespace phos::gfx;

TEST_CASE("FIT pillarboxes a 4:3 canvas on 16:9", "[viewport]") {
    ViewportParams p;
    p.fb_w = 1920;
    p.fb_h = 1080;
    CHECK(compute_viewport(p) == Rect{240, 0, 1440, 1080});
}

TEST_CASE("FIT fills a 4:3 framebuffer exactly", "[viewport]") {
    ViewportParams p;
    p.fb_w = 1024;
    p.fb_h = 768;
    CHECK(compute_viewport(p) == Rect{0, 0, 1024, 768});
}

TEST_CASE("INTEGER picks the largest whole multiple", "[viewport]") {
    ViewportParams p;
    p.fb_w = 1920;
    p.fb_h = 1080;
    p.mode = ScaleMode::Integer;
    CHECK(compute_viewport(p) == Rect{448, 156, 1024, 768});
    p.fb_w = 400; // smaller than 1x falls back to FIT
    p.fb_h = 300;
    CHECK(compute_viewport(p) == Rect{0, 0, 400, 300});
}

TEST_CASE("STRETCH fills the available area", "[viewport]") {
    ViewportParams p;
    p.fb_w = 1920;
    p.fb_h = 1080;
    p.mode = ScaleMode::Stretch;
    CHECK(compute_viewport(p) == Rect{0, 0, 1920, 1080});
}

TEST_CASE("panel aspect override: 4:3 panel fed 1920x1080 needs the full signal width", "[viewport]") {
    const double par = pixel_aspect_from_panel(4.0 / 3.0, 1920, 1080);
    CHECK(par == Catch::Approx(0.75));
    ViewportParams p;
    p.fb_w = 1920;
    p.fb_h = 1080;
    p.pixel_aspect = par;
    // 4:3 canvas / 0.75 = 16:9 in signal pixels: fills the signal, appears 4:3 on the panel.
    CHECK(compute_viewport(p) == Rect{0, 0, 1920, 1080});
    CHECK(pixel_aspect_from_panel(0.0, 1920, 1080) == 1.0);
}

TEST_CASE("overscan insets shrink the area before fitting", "[viewport]") {
    ViewportParams p;
    p.fb_w = 1000;
    p.fb_h = 750;
    p.overscan = Insets{0.05f, 0.05f, 0.0f, 0.0f};
    const Rect r = compute_viewport(p);
    CHECK(r.w == 900);
    CHECK(r.h == 675);
    CHECK(r.x == 50);
    CHECK(r.y == 37);
}

TEST_CASE("framebuffer_to_canvas inverts the letterbox", "[viewport]") {
    const Rect vp{240, 0, 1440, 1080};
    const auto mid = framebuffer_to_canvas(vp, 512, 384, 0.0f, 240 + 720, 540);
    REQUIRE(mid);
    CHECK(mid->x == Catch::Approx(256.0f));
    CHECK(mid->y == Catch::Approx(192.0f));
    CHECK_FALSE(framebuffer_to_canvas(vp, 512, 384, 0.0f, 100, 540)); // in the pillarbox
    const auto corner = framebuffer_to_canvas(vp, 512, 384, 0.0f, 240, 0);
    REQUIRE(corner);
    CHECK(corner->x == Catch::Approx(0.0f));
}

TEST_CASE("curvature keeps the centre and pushes edges outward", "[viewport]") {
    float u = 0.5f;
    float v = 0.5f;
    crt_distort(0.5f, u, v);
    CHECK(u == Catch::Approx(0.5f));
    u = 0.95f;
    v = 0.5f;
    crt_distort(0.5f, u, v);
    CHECK(u > 0.95f);
}

TEST_CASE("Side keys fill the margins of wider screens", "[viewport][sidekeys]") {
    ViewportParams p;
    p.fb_w = 1920;
    p.fb_h = 1080;
    SECTION("16:9: 85 canvas px per side, the screen fills the width") {
        const ScreenLayout s = compute_screen_layout(p, SideKeys::Auto);
        CHECK(s.side_w == 85);
        CHECK(s.viewport.y == 0);
        CHECK(s.viewport.h == 1080);
        CHECK(s.viewport.x <= 2);
        CHECK(s.viewport.w >= 1916);
    }
    SECTION("OFF keeps the plain 4:3 viewport") {
        const ScreenLayout s = compute_screen_layout(p, SideKeys::Off);
        CHECK(s.side_w == 0);
        CHECK(s.viewport == compute_viewport(p));
    }
    SECTION("16:10 (a MacBook screen): just wide enough") {
        p.fb_w = 1440;
        p.fb_h = 900;
        CHECK(compute_screen_layout(p, SideKeys::Auto).side_w == 51);
    }
    SECTION("ultra-wide screens stop at the maximum width") {
        p.fb_w = 3440;
        p.fb_h = 1440;
        CHECK(compute_screen_layout(p, SideKeys::Auto).side_w == kSideMaxW);
    }
    SECTION("overscan takes its share of the margin") {
        p.overscan = Insets{0.05f, 0.05f, 0.0f, 0.0f};
        CHECK(compute_screen_layout(p, SideKeys::Auto).side_w == 51); // (240 - 96) / 2.8125
    }
}

TEST_CASE("Side keys on a 4:3 screen: AUTO hides them, ON shrinks the canvas", "[viewport][sidekeys]") {
    ViewportParams p;
    p.fb_w = 1024;
    p.fb_h = 768;
    const ScreenLayout autos = compute_screen_layout(p, SideKeys::Auto);
    CHECK(autos.side_w == 0);
    CHECK(autos.viewport == Rect{0, 0, 1024, 768});
    const ScreenLayout on = compute_screen_layout(p, SideKeys::On);
    CHECK(on.side_w == kSideMinW);
    CHECK(on.viewport.w == 1024);                                    // 512 + 2 x 48 across the width
    CHECK(on.viewport.h == Catch::Approx(768.0 * 512 / 608).margin(1)); // letterboxed
}

TEST_CASE("Side key mode names", "[viewport][sidekeys]") {
    for (const SideKeys m : {SideKeys::Off, SideKeys::Auto, SideKeys::On}) {
        CHECK(parse_side_keys(side_keys_name(m)) == m);
    }
    CHECK(parse_side_keys("auto") == SideKeys::Auto);
    CHECK_FALSE(parse_side_keys("SOMETIMES"));
}
