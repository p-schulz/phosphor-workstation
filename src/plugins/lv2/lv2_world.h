#pragma once

#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include <lilv/lilv.h>
#include <lv2/urid/urid.h>

// The process-wide LV2 world behind lv2_plugin.h (internal to src/plugins/lv2/): lilv's model of the
// installed bundles, the URID map every instance shares, and the nodes the host asks about.
// Created on first use; the model is read and changed on the UI thread only.
namespace phos::plugins::lv2::detail {

// URIDs: thread-safe (plugins map at instantiation, some from their worker or, against the spec's
// advice, from run(): the lock is then taken inside the plugin's foreign scope).
class UridMap {
public:
    UridMap();
    LV2_URID map(const char* uri);
    const char* unmap(LV2_URID urid);
    LV2_URID_Map* map_feature() { return &map_; }
    LV2_URID_Unmap* unmap_feature() { return &unmap_; }

private:
    std::mutex mutex_;
    std::unordered_map<std::string, LV2_URID> ids_;
    std::deque<std::string> uris_; // index urid - 1; a deque keeps the c_str() of each stable
    LV2_URID_Map map_{};
    LV2_URID_Unmap unmap_{};
};

// Nodes for the classes and properties the host reads.
struct Nodes {
    LilvNode* audio_port = nullptr;
    LilvNode* control_port = nullptr;
    LilvNode* atom_port = nullptr;
    LilvNode* cv_port = nullptr;
    LilvNode* input_port = nullptr;
    LilvNode* output_port = nullptr;
    LilvNode* midi_event = nullptr;
    LilvNode* time_position = nullptr;
    LilvNode* connection_optional = nullptr;
    LilvNode* instrument_plugin = nullptr;
    LilvNode* integer = nullptr;
    LilvNode* toggled = nullptr;
    LilvNode* enumeration = nullptr;
    LilvNode* logarithmic = nullptr;
    LilvNode* sample_rate = nullptr;
    LilvNode* reports_latency = nullptr;
    LilvNode* designation = nullptr;
    LilvNode* latency = nullptr;
    LilvNode* freewheeling = nullptr;
    LilvNode* enabled = nullptr;
    LilvNode* not_on_gui = nullptr;
    LilvNode* minimum_size = nullptr;
    LilvNode* unit = nullptr;
    LilvNode* unit_symbol = nullptr;
    LilvNode* minor_version = nullptr;
    LilvNode* micro_version = nullptr;
    LilvNode* worker_interface = nullptr;
    LilvNode* state_interface = nullptr;
    LilvNode* required_option = nullptr;
};

class World {
public:
    static World& get();
    World(const World&) = delete;
    World& operator=(const World&) = delete;

    LilvWorld* lilv() const { return world_; }
    const Nodes& nodes() const { return nodes_; }
    UridMap& urids() { return urids_; }

    // The plugin with `uri`; loads the bundle at `bundle` first when the installed set lacks it (a
    // bundle in PHOSPHOR_LV2_PATH, or one installed after the world was loaded). nullptr if none.
    const LilvPlugin* plugin(const std::string& uri, const std::string& bundle);
    // The plugins whose bundle is the folder at `bundle`, loading it when needed.
    std::vector<const LilvPlugin*> plugins_in(const std::string& bundle);

private:
    World();
    ~World();
    void load_bundle(const std::string& bundle);

    LilvWorld* world_ = nullptr;
    Nodes nodes_;
    UridMap urids_;
};

// The bundle URI lilv uses for the folder `path` ("file:///usr/lib/lv2/foo.lv2/").
std::string bundle_uri(const std::string& path);

} // namespace phos::plugins::lv2::detail
