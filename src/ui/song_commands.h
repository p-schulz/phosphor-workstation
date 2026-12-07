#pragma once

#include <optional>
#include <string>
#include <vector>

#include "ui/commands.h"
#include "ui/ui.h"

namespace phos::ui {

// TEMPO, SIG, SWING, TAP, METRO, MODE, QUANTIZE, TRACK. Returns the INFO reply, or nullopt when the
// verb is not one of these. `taps`: TAP history (seconds).
std::optional<std::string> run_song_command(Ui& ui, const Command& cmd, std::vector<double>& taps);

// M7 (ui/mix_commands.cpp): VAPOR, FX, SEND, RETURN, TRACKTYPE and LOOP <n> FROM|CLEAR|BARS|SYNC|QUANT.
std::optional<std::string> run_mix_command(Ui& ui, const Command& cmd);

// M10 (ui/plugin_commands.cpp): PLUGINS, PLUGIN <NAME> | PARAM | NEXT | PREV, FX <SLOT> PLUGIN <NAME>.
// PLUGINS SCAN / RESCAN go to the host.
std::optional<std::string> run_plugin_command(Ui& ui, const Command& cmd);

// The plugin Page X and PLUGIN PARAM work on: the one chosen there, else the current instrument's,
// else the first the document uses; 0 = none.
std::uint32_t shown_plugin(const Ui& ui);
// Where a plugin is used, for the screen: "INSTRUMENT 03", "TRACK 2 INSERT 1", "RETURN A".
std::string plugin_place(const model::Document& doc, std::uint32_t uid);

} // namespace phos::ui
