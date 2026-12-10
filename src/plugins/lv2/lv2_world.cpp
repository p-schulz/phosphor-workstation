#include "plugins/lv2/lv2_world.h"

#include <cstring>

#include <lv2/atom/atom.h>
#include <lv2/core/lv2.h>
#include <lv2/midi/midi.h>
#include <lv2/options/options.h>
#include <lv2/port-props/port-props.h>
#include <lv2/resize-port/resize-port.h>
#include <lv2/state/state.h>
#include <lv2/time/time.h>
#include <lv2/units/units.h>
#include <lv2/worker/worker.h>

namespace phos::plugins::lv2::detail {

UridMap::UridMap() {
    map_.handle = this;
    map_.map = [](LV2_URID_Map_Handle h, const char* uri) { return static_cast<UridMap*>(h)->map(uri); };
    unmap_.handle = this;
    unmap_.unmap = [](LV2_URID_Unmap_Handle h, LV2_URID u) { return static_cast<UridMap*>(h)->unmap(u); };
}

LV2_URID UridMap::map(const char* uri) {
    if (!uri) {
        return 0;
    }
    const std::lock_guard lock(mutex_);
    if (auto it = ids_.find(uri); it != ids_.end()) {
        return it->second;
    }
    uris_.emplace_back(uri);
    const auto id = static_cast<LV2_URID>(uris_.size());
    ids_.emplace(uris_.back(), id);
    return id;
}

const char* UridMap::unmap(LV2_URID urid) {
    const std::lock_guard lock(mutex_);
    return urid >= 1 && urid <= uris_.size() ? uris_[urid - 1].c_str() : nullptr;
}

World& World::get() {
    static World world; // created on first use (thread-safe), freed at exit
    return world;
}

World::World() {
    world_ = lilv_world_new();
    lilv_world_load_all(world_); // LV2_PATH or the default folders
    auto uri = [&](const char* u) { return lilv_new_uri(world_, u); };
    nodes_.audio_port = uri(LV2_CORE__AudioPort);
    nodes_.control_port = uri(LV2_CORE__ControlPort);
    nodes_.atom_port = uri(LV2_ATOM__AtomPort);
    nodes_.cv_port = uri(LV2_CORE__CVPort);
    nodes_.input_port = uri(LV2_CORE__InputPort);
    nodes_.output_port = uri(LV2_CORE__OutputPort);
    nodes_.midi_event = uri(LV2_MIDI__MidiEvent);
    nodes_.time_position = uri(LV2_TIME__Position);
    nodes_.connection_optional = uri(LV2_CORE__connectionOptional);
    nodes_.instrument_plugin = uri(LV2_CORE__InstrumentPlugin);
    nodes_.integer = uri(LV2_CORE__integer);
    nodes_.toggled = uri(LV2_CORE__toggled);
    nodes_.enumeration = uri(LV2_CORE__enumeration);
    nodes_.logarithmic = uri(LV2_PORT_PROPS__logarithmic);
    nodes_.sample_rate = uri(LV2_CORE__sampleRate);
    nodes_.reports_latency = uri(LV2_CORE__reportsLatency);
    nodes_.designation = uri(LV2_CORE__designation);
    nodes_.latency = uri(LV2_CORE__latency);
    nodes_.freewheeling = uri(LV2_CORE__freeWheeling);
    nodes_.enabled = uri(LV2_CORE__enabled);
    nodes_.not_on_gui = uri(LV2_PORT_PROPS__notOnGUI);
    nodes_.minimum_size = uri(LV2_RESIZE_PORT__minimumSize);
    nodes_.unit = uri(LV2_UNITS__unit);
    nodes_.unit_symbol = uri(LV2_UNITS__symbol);
    nodes_.minor_version = uri(LV2_CORE__minorVersion);
    nodes_.micro_version = uri(LV2_CORE__microVersion);
    nodes_.worker_interface = uri(LV2_WORKER__interface);
    nodes_.state_interface = uri(LV2_STATE__interface);
    nodes_.required_option = uri(LV2_OPTIONS__requiredOption);
}

World::~World() {
    for (LilvNode* n :
         {nodes_.audio_port,     nodes_.control_port,   nodes_.atom_port,        nodes_.cv_port,
          nodes_.input_port,     nodes_.output_port,    nodes_.midi_event,       nodes_.time_position,
          nodes_.connection_optional, nodes_.instrument_plugin, nodes_.integer, nodes_.toggled,
          nodes_.enumeration,    nodes_.logarithmic,    nodes_.sample_rate,      nodes_.reports_latency,
          nodes_.designation,    nodes_.latency,        nodes_.freewheeling,     nodes_.enabled,
          nodes_.not_on_gui,     nodes_.minimum_size,   nodes_.unit,             nodes_.unit_symbol,
          nodes_.minor_version,  nodes_.micro_version,  nodes_.worker_interface, nodes_.state_interface,
          nodes_.required_option}) {
        lilv_node_free(n);
    }
    lilv_world_free(world_);
}

std::string bundle_uri(const std::string& path) {
    std::string p = path;
    while (p.size() > 1 && p.back() == '/') {
        p.pop_back();
    }
    LilvNode* node = lilv_new_file_uri(World::get().lilv(), nullptr, p.c_str());
    std::string uri = node ? lilv_node_as_uri(node) : "";
    lilv_node_free(node);
    return uri + "/";
}

void World::load_bundle(const std::string& bundle) {
    LilvNode* node = lilv_new_uri(world_, bundle_uri(bundle).c_str());
    lilv_world_load_bundle(world_, node);
    lilv_node_free(node);
}

std::vector<const LilvPlugin*> World::plugins_in(const std::string& bundle) {
    const std::string uri = bundle_uri(bundle);
    auto collect = [&] {
        std::vector<const LilvPlugin*> out;
        const LilvPlugins* all = lilv_world_get_all_plugins(world_);
        LILV_FOREACH (plugins, it, all) {
            const LilvPlugin* p = lilv_plugins_get(all, it);
            if (uri == lilv_node_as_uri(lilv_plugin_get_bundle_uri(p))) {
                out.push_back(p);
            }
        }
        return out;
    };
    auto out = collect();
    if (out.empty()) {
        load_bundle(bundle);
        out = collect();
    }
    return out;
}

const LilvPlugin* World::plugin(const std::string& uri, const std::string& bundle) {
    LilvNode* node = lilv_new_uri(world_, uri.c_str());
    const LilvPlugins* all = lilv_world_get_all_plugins(world_);
    const LilvPlugin* p = lilv_plugins_get_by_uri(all, node);
    if (!p && !bundle.empty()) {
        load_bundle(bundle);
        p = lilv_plugins_get_by_uri(lilv_world_get_all_plugins(world_), node);
    }
    lilv_node_free(node);
    return p;
}

} // namespace phos::plugins::lv2::detail
