#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "engine/plugin.h"
#include "plugins/plugin_class.h"

// LV2 hosting (M10 P4, docs/plugins.md §6). This header is free of lilv and LV2 headers; they stay
// inside src/plugins/lv2/. UI thread, except the processor's process() (audio thread) and its worker
// thread.
namespace phos::plugins::lv2 {

// The LV2 folders: LV2_PATH (separated by ':') or lilv's default list, then those in
// PHOSPHOR_LV2_PATH. The bundles in them (folders, usually named *.lv2) that describe at least one
// plugin, sorted.
std::vector<std::string> find_bundles();

// The plugins of the bundle at `path`, loaded in this process; with `try_load`, each one is
// instantiated at 48 kHz, activated and run for one block. Crashes here end the process: the scan
// runs it in a child process (`phosphor --scan-plugin`).
bool scan_bundle(const std::string& path, bool try_load, std::vector<PluginClass>& out, std::string& error);

// A set-up, active instance of the plugin with URI `uri` (found in the bundle at `bundle` if the
// installed set does not have it), with `state` (from save_state) restored, or the plugin's default
// state when `state` is empty. `skip_cleanup`: the plugin's cleanup is never called (it hung in the
// scan; PluginClass::hangs_on_free). nullptr and `error` when it fails.
std::unique_ptr<engine::PluginProcessor> create(const std::string& bundle, const std::string& uri,
                                                double sample_rate, std::span<const std::uint8_t> state,
                                                bool skip_cleanup, std::string& error);

} // namespace phos::plugins::lv2
