// Page R — MIDI learn for the header fields (SEC .. REPEAT): tempo, swing, steps and the choices.
// The grid, the order row and the transport buttons are not values (LEARN PLAY binds a button).

#include <algorithm>
#include <cmath>

#include "ui/midi_learn.h"
#include "ui/pages/composer_page.h"
#include "ui/ui.h"

namespace phos::ui::composer {

namespace {

constexpr std::array<const char*, kRepeat + 1> kNames = {"SECTION",   "PATTERN",   "STEPS",    "GRID",
                                                         "TEMPO",     "SIGNATURE", "SWING",    "PLAY MODE",
                                                         "METRONOME", "COUNT-IN",  "QUANTIZE", "REPEATS"};

} // namespace

std::optional<LearnTarget> ComposerPage::learn_target(const Ui&) const {
    if (auto_ || focus_ < kSec || focus_ > kRepeat) {
        return std::nullopt;
    }
    return LearnTarget{kNames[static_cast<std::size_t>(focus_)], {focus_, 0, 0, 0}};
}

std::optional<std::string> ComposerPage::learn_apply(Ui& ui, const LearnTarget& t, const ControlValue& v) {
    const int field = t.at[0];
    if (field < kSec || field > kRepeat) {
        return std::nullopt;
    }
    const int saved = focus_;
    focus_ = field;
    if (v.relative) {
        for (int k = 0; k < std::abs(v.steps); ++k) {
            change(ui, v.steps > 0 ? 1 : -1, false);
        }
    } else {
        set_unit(ui, v.unit);
    }
    focus_ = saved;
    std::string text = value_text(field, ui.app().workspace().doc().song);
    const auto first = text.find_first_not_of(' ');
    return t.name + " " + (first == std::string::npos ? std::string{} : text.substr(first));
}

void ComposerPage::set_unit(Ui& ui, float unit) {
    model::Workspace& ws = ui.app().workspace();
    if (focus_ == kSec) {
        ws.select_section(unit_index(unit, model::kSections));
        return;
    }
    Song s = ws.doc().song;
    model::Section& sec = s.sections[static_cast<std::size_t>(s.current_section)];
    model::Pattern& p = s.pattern();
    const char* label = "";
    switch (focus_) {
    case kPat:
        sec.pattern = unit_index(unit, static_cast<int>(s.patterns.size()));
        label = "SECTION PATTERN";
        break;
    case kSteps:
        p.steps = unit_index(unit, 64) + 1; // 1..64; longer patterns with the keys
        label = "STEPS";
        break;
    case kGrid:
        p.grid = kGrids[static_cast<std::size_t>(unit_index(unit, static_cast<int>(kGrids.size())))];
        label = "GRID";
        break;
    case kBpm:
        sec.bpm10 = static_cast<int>(std::lround(unit_value(unit, 40.0f, 240.0f, false, 0.5f) * 10.0f)); // 40..240 BPM
        label = "TEMPO";
        break;
    case kSig:
        sec.sig_num = unit_index(unit, 16) + 1;
        label = "SIGNATURE";
        break;
    case kSwing:
        s.swing = unit_index(unit, 26) + 50;
        label = "SWING";
        break;
    case kMode:
        s.play_mode = unit >= 0.5f ? model::PlayMode::Song : model::PlayMode::Pattern;
        label = "PLAY MODE";
        break;
    case kMetro:
        s.metronome = static_cast<model::MetronomeMode>(unit_index(unit, 3));
        label = "METRONOME";
        break;
    case kCount:
        s.count_in_bars = unit_index(unit, 3);
        label = "COUNT-IN";
        break;
    case kQuant: {
        const int i = unit_index(unit, static_cast<int>(kGrids.size()) + 1); // 0 = OFF
        s.quantize_on_record = i > 0;
        if (i > 0) {
            s.record_quantize = kGrids[static_cast<std::size_t>(i - 1)];
        }
        label = "QUANTIZE";
        break;
    }
    case kRepeat:
        sec.repeats = unit_index(unit, 99) + 1;
        label = "REPEATS";
        break;
    default:
        return;
    }
    ws.set_song(s, label, ui.app().time_s());
}

} // namespace phos::ui::composer
