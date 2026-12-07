#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "engine/plugin.h"

// VST3 hosting (M10 P1, docs/plugins.md §4). This header is free of SDK headers; the SDK (3.8, MIT)
// stays inside src/plugins/vst3/. UI thread, except Processor::process (audio thread).
namespace phos::plugins::vst3 {

// One plugin class of a module, as the scan reports it.
struct ClassEntry {
    std::string id; // class UID, 32 hex digits
    std::string name;
    std::string vendor;
    std::string version;
    std::string categories; // sub-categories, "Instrument|Synth", "Fx|Delay"
    bool instrument = false;
    bool loads = false; // an instance could be created, set up and activated
    std::string error;  // why not
};

// The folders this platform's hosts search (the SDK's list), then those in PHOSPHOR_VST3_PATH
// (separated by ':'). Existing .vst3 bundles in them, sorted.
std::vector<std::string> find_modules();

// Loads the module at `path` in this process and lists its audio-effect classes; with `try_load`,
// creates, sets up and activates each one at 48 kHz. Crashes here end the process: the scan runs it
// in a child process (`phosphor --scan-plugin`).
bool scan_module(const std::string& path, bool try_load, std::vector<ClassEntry>& out, std::string& error);

// A set-up, active instance of class `class_id` from the module at `path`, with `state` (from
// save_state) restored. nullptr and `error` when it fails.
std::unique_ptr<engine::PluginProcessor> create(const std::string& path, const std::string& class_id,
                                                double sample_rate, std::span<const std::uint8_t> state,
                                                std::string& error);

} // namespace phos::plugins::vst3
