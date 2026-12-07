#pragma once

#include "gfx/canvas.h"
#include "ui/input.h"
#include "ui/ui.h"

// Page 3, MAP view (MIDI learn, PLAN.md §7.6): every learned controller with its mode and target.
// UP / DOWN pick a mapping, LEFT / RIGHT switch ABS / REL / REL2, DELETE removes it. Mappings
// are settings (settings.json), not part of a project.
namespace phos::ui {

class MidiMapView {
public:
    static constexpr int kZoneBase = 4000; // + row * 4 + 0..2 mode, 3 = delete

    bool on_key(const InputEvent& ev, Ui& ui);
    void on_zone(int zone, int wheel, Ui& ui);
    void draw(gfx::Canvas& c, const Ui& ui, bool fields) const;

private:
    void set_mode(Ui& ui, int row, int mode) const;
    int focus_ = 0;
    mutable int top_ = 0; // first row shown
};

} // namespace phos::ui
