#pragma once

#include <optional>
#include <string>
#include <vector>

#include "ui/page.h"
#include "ui/settings.h"

// MIDI learn (PLAN.md §7.6) on the UI thread: binds the next controller to the focused page field
// or to a command, and applies incoming controllers to their targets. The engine consumes learned
// controllers (no THRU, no mod wheel / sustain) and hands them to the UI with every other CC.
namespace phos::ui {

class Ui;

// A controller value decoded for its mode.
ControlValue decode_cc(CcMode mode, int value);
// An absolute position (0..1) on lo..hi: logarithmic when `log_scale` (frequencies, times; lo > 0),
// snapped to `step` when > 0.
float unit_value(float unit, float lo, float hi, bool log_scale = false, float step = 0.0f);
// An absolute position on one of `count` choices (0..count-1).
int unit_index(float unit, int count);
// "CC 74 CH 1" / "CC 74 ANY CH".
std::string cc_name(int cc, int channel);
// What a mapping controls: "PAGE 7 CUTOFF HZ" or "> PLAY".
std::string target_name(const MidiMapping& m);

class MidiLearn {
public:
    void start_field(std::string page, LearnTarget target);
    void start_command(std::string command);
    void cancel() { pending_.reset(); }
    bool active() const { return pending_.has_value(); }
    std::string pending_name() const { return pending_ ? target_name(*pending_) : std::string{}; }

    // A received control change: binds it while learning, else drives every mapping for it.
    // Returns text for the INFO line (empty: nothing to show).
    std::string on_cc(Ui& ui, int channel, int cc, int value);
    // The mappings changed (cleared, mode switched): forget the per-mapping state.
    void reset_state() { last_.clear(); }

private:
    std::optional<MidiMapping> pending_;
    std::vector<int> last_; // last value per mapping, -1 = none yet (commands fire on the rise)
};

} // namespace phos::ui
