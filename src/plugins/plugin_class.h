#pragma once

#include <string>

// One plugin class of a module (VST3 class, LV2 plugin), as a scan reports it. The same fields serve
// every format.
namespace phos::plugins {

struct PluginClass {
    std::string id; // VST3: class UID, 32 hex digits; LV2: the plugin URI
    std::string name;
    std::string vendor;
    std::string version;
    std::string categories; // "Instrument|Synth", "Fx|Delay"
    bool instrument = false;
    bool loads = false; // an instance could be created, set up and activated
    std::string error;  // why not
    // Its cleanup did not return in the scan (LSP 1.2.5 on aarch64): instances are deactivated but
    // never cleaned up, which leaks them instead of freezing the UI thread.
    bool hangs_on_free = false;
};

} // namespace phos::plugins
