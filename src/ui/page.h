#pragma once

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "gfx/canvas.h"
#include "ui/input.h"

namespace phos::ui {

class Ui;

// MIDI learn (PLAN.md §7.6): a controller value for a page field. Absolute controllers (CC 0..127)
// arrive as a position 0..1 across the field's range, relative encoders as signed steps.
struct ControlValue {
    bool relative = false;
    int steps = 0;
    float unit = 0.0f;
};

// The field a controller is bound to: its name for the screen and the page's own address for it
// (the cursor state that selects it; meaning per page).
struct LearnTarget {
    std::string name;
    std::array<int, 4> at{};
};

// One full screen. Pages are immediate-mode: draw() renders from current state, update() and the
// event hooks mutate it. Light-pen targets are registered during draw() via Ui::add_zone() and hit
// on the next frame.
class Page {
public:
    virtual ~Page() = default;

    virtual std::string_view id() const = 0;    // "1", "S", "H", "TESTCARD"
    virtual std::string_view title() const = 0; // shown in docs / help
    // Full-canvas pages (TESTCARD) draw without the screen chrome.
    virtual bool full_canvas() const { return false; }
    // Pages with editable fields accept FIELD focus (arrows, +/-).
    virtual bool has_fields() const { return false; }

    virtual void enter(Ui&) {}
    // "P3 OUT": a page with several views shows the one named (upper case). False if unknown.
    virtual bool show(std::string_view /*view*/) { return false; }
    virtual void update(const InputState&, Ui&) {}
    // Key event while this page has focus. Return true when consumed.
    virtual bool on_key(const InputEvent&, Ui&) { return false; }
    // Light pen pressed on one of this page's zones. `wheel` != 0 for scroll over a zone.
    virtual void on_zone(int /*zone*/, int /*wheel*/, Ui&) {}

    // MIDI learn: the focused field as a target (nullopt: nothing learnable has focus), and a
    // controller applied to a learned target. learn_apply returns the field and its new value for
    // the INFO line, or nullopt when the target no longer exists on this page.
    virtual std::optional<LearnTarget> learn_target(const Ui&) const { return std::nullopt; }
    virtual std::optional<std::string> learn_apply(Ui&, const LearnTarget&, const ControlValue&) {
        return std::nullopt;
    }

    virtual void draw(gfx::Canvas& canvas, const Ui& ui) const = 0;
};

} // namespace phos::ui
