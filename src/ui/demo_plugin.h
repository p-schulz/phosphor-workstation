#pragma once

#include <memory>
#include <vector>

#include "engine/plugin.h"

// Plugins for headless renders and tests (format "DEMO"): Page X needs a catalog and instances
// with parameters to show, and a golden image must not depend on what is installed. They make no
// sound. Not offered by the windowed app.
namespace phos::ui {

// DEMO PIANO, DEMO SYNTH (instruments), DEMO DELAY, DEMO EQ, DEMO REVERB (effects).
const std::vector<engine::PluginChoice>& demo_plugin_catalog();
// A silent processor with the parameters of the demo plugin `name` (DEMO SYNTH has 20).
std::unique_ptr<engine::PluginProcessor> make_demo_plugin(const std::string& name);

} // namespace phos::ui
