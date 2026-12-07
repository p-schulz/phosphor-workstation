#include "ui/pages/midi_map_view.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <string>

#include "ui/layout.h"
#include "ui/midi_learn.h"
#include "ui/widgets.h"

namespace phos::ui {

namespace {

constexpr int kFirstRow = 5;
constexpr int kRowsShown = 20; // rows 5..24

} // namespace

bool MidiMapView::on_key(const InputEvent& ev, Ui& ui) {
    const int n = static_cast<int>(ui.app().midi_config().mappings.size());
    if (ev.type != InputEvent::Type::Key) {
        return false;
    }
    switch (ev.key) {
    case Key::Up:
        if (focus_ == 0 || n == 0) {
            ui.set_focus(Focus::Command);
        } else {
            --focus_;
        }
        return true;
    case Key::Down:
    case Key::Tab:
        focus_ = std::min(focus_ + 1, std::max(0, n - 1));
        return true;
    case Key::Left:
    case Key::Right:
        if (focus_ < n) {
            const int mode = static_cast<int>(ui.app().midi_config().mappings[static_cast<std::size_t>(focus_)].mode);
            set_mode(ui, focus_, (mode + (ev.key == Key::Right ? 1 : 2)) % 3);
        }
        return true;
    case Key::Delete:
    case Key::Backspace:
        if (focus_ < n) {
            ui.execute("MAP CLEAR " + std::to_string(focus_ + 1));
            focus_ = std::max(0, std::min(focus_, n - 2));
        }
        return true;
    default:
        return false;
    }
}

void MidiMapView::on_zone(int zone, int wheel, Ui& ui) {
    const int row = (zone - kZoneBase) / 4;
    const int part = (zone - kZoneBase) % 4;
    if (row < 0 || row >= static_cast<int>(ui.app().midi_config().mappings.size())) {
        return;
    }
    focus_ = row;
    if (wheel != 0) {
        const int mode = static_cast<int>(ui.app().midi_config().mappings[static_cast<std::size_t>(row)].mode);
        set_mode(ui, row, (mode + (wheel > 0 ? 1 : 2)) % 3);
    } else if (part == 3) {
        ui.execute("MAP CLEAR " + std::to_string(row + 1));
    } else {
        set_mode(ui, row, part);
    }
}

void MidiMapView::set_mode(Ui& ui, int row, int mode) const {
    ui.execute("MAP " + std::to_string(row + 1) + " " + std::string(kCcModeNames[static_cast<std::size_t>(mode)]));
}

void MidiMapView::draw(gfx::Canvas& c, const Ui& ui, bool fields) const {
    const auto& maps = ui.app().midi_config().mappings;
    const int n = static_cast<int>(maps.size());
    char title[48];
    std::snprintf(title, sizeof title, "MIDI LEARN MAP (%d OF %zu)", n, kMaxMappings);
    widgets::frame(c, ui, gfx::Rect{2, py(2) + 6, kCanvasW - 4, py(26) - (py(2) + 6)}, title);
    widgets::small_text(c, ui, px(2), py(4) + 2, "NO", gfx::kInkDim);
    widgets::small_text(c, ui, px(5), py(4) + 2, "CONTROLLER", gfx::kInkDim);
    widgets::small_text(c, ui, px(18), py(4) + 2, "MODE", gfx::kInkDim);
    widgets::small_text(c, ui, px(33), py(4) + 2, "TARGET", gfx::kInkDim);

    if (n == 0) {
        widgets::text(c, ui, 3, 7, "NO CONTROLLERS LEARNED YET.", gfx::kInkDim);
        widgets::text(c, ui, 3, 9, "A VALUE: FOCUS IT ON ANY PAGE (DOWN ARROW),", gfx::kInkDim);
        widgets::text(c, ui, 3, 10, "PRESS L, THEN MOVE A KNOB OR FADER.", gfx::kInkDim);
        widgets::text(c, ui, 3, 12, "A FUNCTION: LEARN <COMMAND>, E.G. LEARN PLAY,", gfx::kInkDim);
        widgets::text(c, ui, 3, 13, "THEN PRESS A BUTTON ON THE CONTROLLER.", gfx::kInkDim);
    }
    const int focus = std::min(focus_, std::max(0, n - 1));
    top_ = std::clamp(top_, std::max(0, focus - kRowsShown + 1), focus);
    static constexpr std::array<std::string_view, 3> kModes = {kCcModeNames[0], kCcModeNames[1], kCcModeNames[2]};
    for (int r = top_; r < n && r < top_ + kRowsShown; ++r) {
        const MidiMapping& m = maps[static_cast<std::size_t>(r)];
        const int row = kFirstRow + r - top_;
        const bool focused = fields && r == focus;
        char num[16];
        std::snprintf(num, sizeof num, "%2d", r + 1);
        widgets::text(c, ui, 2, row, num, focused ? gfx::kInkCursor : gfx::kInkDim);
        widgets::text(c, ui, 5, row, cc_name(m.cc, m.channel));
        widgets::option_group(c, ui, 18, row, kModes, static_cast<int>(m.mode), focused, kZoneBase + r * 4);
        std::string target = target_name(m);
        if (target.size() > 25) {
            target.resize(25);
        }
        widgets::text(c, ui, 33, row, target, m.command.empty() ? gfx::kInkText : gfx::kInkAccent);
        widgets::button(c, ui, 59, row, "DEL", false, kZoneBase + r * 4 + 3);
    }
    if (n > kRowsShown) {
        char more[32];
        std::snprintf(more, sizeof more, "%d-%d OF %d", top_ + 1, std::min(n, top_ + kRowsShown), n);
        widgets::small_text(c, ui, px(50), py(4) + 2, more, gfx::kInkDim);
    }
    widgets::small_text(c, ui, px(1), py(26) + 2,
                        "L ON A FOCUSED VALUE (ANY PAGE) LEARNS IT. LEARN <COMMAND> BINDS A BUTTON.", gfx::kInkDim);
    widgets::small_text(c, ui, px(1), py(27) + 2,
                        "ABS: KNOB / FADER 0-127. REL: ENCODER 64+-N. REL2: ENCODER 1 / 127. DELETE REMOVES.",
                        gfx::kInkDim);
}

} // namespace phos::ui
