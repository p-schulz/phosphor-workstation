#include "ui/midi_learn.h"

#include <algorithm>
#include <charconv>
#include <cmath>

#include "core/text.h"
#include "ui/commands.h"
#include "ui/ui.h"

namespace phos::ui {

ControlValue decode_cc(CcMode mode, int value) {
    ControlValue v;
    switch (mode) {
    case CcMode::Absolute:
        v.unit = static_cast<float>(std::clamp(value, 0, 127)) / 127.0f;
        break;
    case CcMode::Relative:
        v.relative = true;
        v.steps = value - 64;
        break;
    case CcMode::Relative2:
        v.relative = true;
        v.steps = value < 64 ? value : value - 128;
        break;
    }
    return v;
}

float unit_value(float unit, float lo, float hi, bool log_scale, float step) {
    unit = std::clamp(unit, 0.0f, 1.0f);
    float v = log_scale && lo > 0.0f ? lo * std::pow(hi / lo, unit) : lo + (hi - lo) * unit;
    if (step > 0.0f) {
        v = std::round(v / step) * step;
    }
    return std::clamp(v, lo, hi);
}

int unit_index(float unit, int count) {
    return std::clamp(static_cast<int>(std::lround(std::clamp(unit, 0.0f, 1.0f) * static_cast<float>(count - 1))), 0,
                      std::max(0, count - 1));
}

std::string cc_name(int cc, int channel) {
    return "CC " + std::to_string(cc) + (channel < 0 ? " ANY CH" : " CH " + std::to_string(channel + 1));
}

std::string target_name(const MidiMapping& m) {
    return m.command.empty() ? "PAGE " + m.page + " " + m.field : "> " + m.command;
}

void MidiLearn::start_field(std::string page, LearnTarget target) {
    MidiMapping m;
    m.page = std::move(page);
    m.field = std::move(target.name);
    m.at = target.at;
    pending_ = std::move(m);
}

void MidiLearn::start_command(std::string command) {
    MidiMapping m;
    m.command = std::move(command);
    pending_ = std::move(m);
}

std::string MidiLearn::on_cc(Ui& ui, int channel, int cc, int value) {
    std::vector<MidiMapping> maps = ui.app().midi_config().mappings;
    if (pending_) {
        MidiMapping m = std::move(*pending_);
        pending_.reset();
        m.cc = cc;
        m.channel = channel;
        // One target per controller: learning a controller again moves it to the new target.
        const auto same = [&](const MidiMapping& o) { return o.cc == cc && o.channel == channel; };
        const auto it = std::find_if(maps.begin(), maps.end(), same);
        if (it != maps.end()) {
            m.mode = it->mode; // an encoder stays an encoder
            *it = m;
        } else if (maps.size() >= kMaxMappings) {
            return "MIDI LEARN: ALL " + std::to_string(kMaxMappings) + " MAPPINGS IN USE (MAP CLEAR <N>)";
        } else {
            maps.push_back(m);
        }
        ui.app().set_midi_mappings(maps);
        last_.clear();
        return "MIDI LEARN: " + cc_name(cc, channel) + " = " + target_name(m);
    }
    last_.resize(maps.size(), -1);
    std::string shown;
    for (std::size_t i = 0; i < maps.size(); ++i) {
        const MidiMapping& m = maps[i];
        if (m.cc != cc || (m.channel >= 0 && m.channel != channel)) {
            continue;
        }
        const ControlValue v = decode_cc(m.mode, value);
        if (!m.command.empty()) {
            // A button runs its command when pressed (the value rises to 64 or more); an encoder
            // on every turn to the right.
            const bool fire = v.relative ? v.steps > 0 : value >= 64 && last_[i] < 64;
            last_[i] = value;
            if (fire) {
                ui.execute(m.command); // shows its own message
            }
            continue;
        }
        Page* page = ui.find_page(m.page);
        if (!page) {
            continue;
        }
        if (const auto text = page->learn_apply(ui, LearnTarget{m.field, m.at}, v)) {
            shown = *text;
        }
    }
    return shown;
}

void Ui::on_cc(int channel, int cc, int value) {
    std::string text = learn_.on_cc(*this, channel, cc, value);
    if (!text.empty()) {
        message(std::move(text));
    }
}

namespace {

std::optional<int> number(std::string_view s) {
    int v = 0;
    const auto [end, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    return ec == std::errc{} && end == s.data() + s.size() ? std::optional<int>(v) : std::nullopt;
}

} // namespace

// LEARN [<command>|CANCEL] and MAP [CLEAR <n>|ALL] [<n> ABS|REL|REL2].
std::optional<std::string> Ui::learn_command(const Command& cmd) {
    if (cmd.verb == "LEARN") {
        if (cmd.arg_is(0, "CANCEL") || (cmd.args.empty() && learn_.active())) {
            learn_.cancel();
            return std::string("MIDI LEARN CANCELLED");
        }
        if (!cmd.args.empty()) {
            const std::string command = cmd.joined_args();
            const auto parsed = parse_command(command);
            const bool known = parsed && (find_verb(parsed->verb) || !page_id_from_verb(parsed->verb).empty());
            if (!known || parsed->verb == "LEARN" || parsed->verb == "MAP") {
                message("LEARN: '" + to_upper(command) + "' IS NOT A COMMAND TO BIND", true);
                return std::string{};
            }
            learn_.start_command(command);
            return "MIDI LEARN: PRESS A BUTTON FOR " + learn_.pending_name() + "  (ESC CANCELS)";
        }
        Page* p = page();
        const auto target = p ? p->learn_target(*this) : std::nullopt;
        if (!target) {
            message("MIDI LEARN: NOTHING TO LEARN HERE. FOCUS A VALUE FIELD (" + std::string(current_page_id()) +
                        "), THEN L",
                    true);
            return std::string{};
        }
        learn_.start_field(std::string(p->id()), *target);
        return "MIDI LEARN: MOVE A CONTROLLER FOR " + learn_.pending_name() + "  (L OR ESC CANCELS)";
    }

    std::vector<MidiMapping> maps = app_.midi_config().mappings;
    const std::string count = std::to_string(maps.size()) + (maps.size() == 1 ? " MAPPING" : " MAPPINGS");
    if (cmd.args.empty()) {
        go_to_page("3");
        page()->show("MAP");
        return "MIDI MAP: " + count;
    }
    if (cmd.arg_is(0, "CLEAR")) {
        if (cmd.arg_is(1, "ALL")) {
            maps.clear();
        } else if (const auto n = cmd.args.size() > 1 ? number(cmd.args[1]) : std::nullopt;
                   n && *n >= 1 && *n <= static_cast<int>(maps.size())) {
            maps.erase(maps.begin() + (*n - 1));
        } else {
            message("MAP CLEAR <1-" + std::to_string(maps.size()) + ">|ALL", true);
            return std::string{};
        }
        app_.set_midi_mappings(maps);
        learn_.reset_state();
        return "MIDI MAP: " + std::to_string(maps.size()) + " LEFT";
    }
    const auto n = number(cmd.args[0]);
    const auto it = cmd.args.size() > 1 ? std::find(kCcModeNames.begin(), kCcModeNames.end(), to_upper(cmd.args[1]))
                                        : kCcModeNames.end();
    if (!n || *n < 1 || *n > static_cast<int>(maps.size()) || it == kCcModeNames.end()) {
        message(std::string(find_verb("MAP")->usage), true);
        return std::string{};
    }
    MidiMapping& m = maps[static_cast<std::size_t>(*n - 1)];
    m.mode = static_cast<CcMode>(it - kCcModeNames.begin());
    app_.set_midi_mappings(maps);
    learn_.reset_state();
    return "MIDI MAP " + std::to_string(*n) + ": " + cc_name(m.cc, m.channel) + " " + std::string(*it);
}

} // namespace phos::ui
