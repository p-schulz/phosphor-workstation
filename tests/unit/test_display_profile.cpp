#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "gfx/palette.h"
#include "ui/display_profile.h"

using namespace phos::ui;

TEST_CASE("display profiles round-trip through JSON", "[profiles]") {
    DisplayProfiles profiles;
    DisplayProfile pvm;
    pvm.monitor = "PVM CLONE";
    pvm.fullscreen = true;
    pvm.scale = phos::gfx::ScaleMode::Integer;
    pvm.panel_aspect = 4.0 / 3.0;
    pvm.overscan = phos::gfx::Insets{0.02f, 0.02f, 0.01f, 0.03f};
    pvm.theme = "AMBER";
    pvm.side_keys = phos::gfx::SideKeys::On;
    pvm.crt.curvature = 0.3f;
    profiles.store(pvm);

    std::string error;
    const auto back = DisplayProfiles::from_json(profiles.to_json(), &error);
    REQUIRE(back);
    CHECK(back->to_json() == profiles.to_json());
    const DisplayProfile got = back->for_monitor("PVM CLONE");
    CHECK(got.fullscreen);
    CHECK(got.scale == phos::gfx::ScaleMode::Integer);
    CHECK(got.panel_aspect == Catch::Approx(4.0 / 3.0));
    CHECK(got.overscan.bottom == Catch::Approx(0.03f));
    CHECK(got.theme == "AMBER");
    CHECK(got.side_keys == phos::gfx::SideKeys::On);
    CHECK(DisplayProfile{}.side_keys == phos::gfx::SideKeys::Auto); // older files: AUTO
}

TEST_CASE("unknown monitors get the default profile", "[profiles]") {
    DisplayProfiles profiles;
    DisplayProfile def;
    def.theme = "GREY";
    profiles.store(def);
    const auto p = profiles.for_monitor("BUILT-IN RETINA");
    CHECK(p.theme == "GREY");
    CHECK(p.monitor == "BUILT-IN RETINA");
    CHECK_FALSE(profiles.has("BUILT-IN RETINA"));
}

TEST_CASE("profiles reject other schema versions", "[profiles]") {
    std::string error;
    CHECK_FALSE(DisplayProfiles::from_json("{\"schemaVersion\": 99}", &error));
    CHECK(error.find("schemaVersion") != std::string::npos);
    CHECK_FALSE(DisplayProfiles::from_json("not json", &error));
}

TEST_CASE("panel aspect accepts labels and ratios", "[profiles]") {
    std::string error;
    const auto p = DisplayProfiles::from_json("{\"schemaVersion\":1,\"monitors\":["
                                              "{\"monitor\":\"A\",\"panelAspect\":\"16:10\"},"
                                              "{\"monitor\":\"B\",\"panelAspect\":\"3:2\"}]}",
                                              &error);
    REQUIRE(p);
    CHECK(p->for_monitor("A").panel_aspect == Catch::Approx(1.6));
    CHECK(p->for_monitor("B").panel_aspect == Catch::Approx(1.5));
    CHECK(panel_aspect_label(16.0 / 9.0) == "16:9");
}

TEST_CASE("LCD theme: an unlit panel with dark ink", "[profiles][theme]") {
    const phos::gfx::Theme* lcd = phos::gfx::find_theme("lcd");
    REQUIRE(lcd);
    CHECK_FALSE(lcd->glow); // no bloom, no shadow mask in the CRT pass
    CHECK(phos::gfx::find_theme("GREEN")->glow);
    auto luma = [&](int ink) {
        const auto& c = lcd->colors[static_cast<std::size_t>(ink)];
        return 0.299 * c.r + 0.587 * c.g + 0.114 * c.b;
    };
    // Inverted: text and the inverse fill are darker than the panel; the depth ramp gets darker.
    CHECK(luma(phos::gfx::kInkText) < luma(phos::gfx::kInkBg) * 0.4);
    CHECK(luma(phos::gfx::kInkBright) < luma(phos::gfx::kInkText));
    for (int i = phos::gfx::kInkRamp1; i < phos::gfx::kInkRamp6; ++i) {
        CHECK(luma(i + 1) < luma(i));
    }
    // Yellow-green: red and green high, blue low.
    const auto& bg = lcd->colors[phos::gfx::kInkBg];
    CHECK(bg.g > bg.b * 2);
    CHECK(bg.r > bg.b * 2);
}
