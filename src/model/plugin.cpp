#include "model/plugin.h"

#include <algorithm>

namespace phos::model {

const PluginRef* find_plugin(const std::vector<PluginRef>& plugins, std::uint32_t uid) {
    if (uid == 0) {
        return nullptr;
    }
    const auto it = std::find_if(plugins.begin(), plugins.end(), [uid](const PluginRef& p) { return p.uid == uid; });
    return it == plugins.end() ? nullptr : &*it;
}

std::uint32_t next_plugin_uid(const std::vector<PluginRef>& plugins) {
    std::uint32_t top = 0;
    for (const PluginRef& p : plugins) {
        top = std::max(top, p.uid);
    }
    return top + 1;
}

} // namespace phos::model
