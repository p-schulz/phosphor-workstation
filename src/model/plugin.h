#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// External plugins (M10, docs/plugins.md, ADR 0002): what the document stores about one plugin
// instance. Instruments of kind PLUGIN and effect slots of type PLUGIN refer to an entry by `uid`.
namespace phos::model {

using PluginState = std::shared_ptr<const std::vector<std::uint8_t>>;

struct PluginRef {
    std::uint32_t uid = 0; // unique within the document; 0 = none
    std::string format;    // "VST3", "LV2", "AU", "CLAP" ("TEST" in tests)
    std::string id;        // VST3 class id, LV2 URI, AU type:subtype:manufacturer, CLAP id
    std::string name;
    std::string vendor;
    std::string version;
    PluginState state; // the plugin's own state, as it last gave it (nullptr: never saved)
    friend bool operator==(const PluginRef&, const PluginRef&) = default;
};

// The entry with `uid`, or nullptr.
const PluginRef* find_plugin(const std::vector<PluginRef>& plugins, std::uint32_t uid);
// A uid not used in `plugins` (1 + the largest).
std::uint32_t next_plugin_uid(const std::vector<PluginRef>& plugins);

} // namespace phos::model
