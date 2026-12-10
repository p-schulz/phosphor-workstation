#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <system_error>
#include <thread>

#include "plugins/lv2/lv2_plugin.h"
#include "plugins/lv2/lv2_processor.h"

namespace phos::plugins::lv2 {

namespace fs = std::filesystem;

namespace {

std::vector<fs::path> split_path(const std::string& list) {
    std::vector<fs::path> out;
    std::size_t start = 0;
    while (start <= list.size()) {
        const std::size_t end = std::min(list.find(':', start), list.size());
        std::string dir = list.substr(start, end - start);
        start = end + 1;
        if (dir.empty()) {
            continue;
        }
        if (dir[0] == '~') {
            const char* home = std::getenv("HOME");
            dir = std::string(home ? home : "") + dir.substr(1);
        }
        out.emplace_back(dir);
    }
    return out;
}

// A bundle is worth a scan when its manifest names a plugin (most bundles in /usr/lib/lv2 are
// specifications, presets or UIs). A cheap text test: the scan itself is in a child process.
bool describes_plugin(const fs::path& bundle) {
    std::ifstream in(bundle / "manifest.ttl");
    std::stringstream text;
    text << in.rdbuf();
    const std::string s = text.str();
    return s.find("lv2:Plugin") != std::string::npos || s.find("lv2core#Plugin") != std::string::npos;
}

std::string version_of(const LilvPlugin* plugin) {
    const auto& n = detail::World::get().nodes();
    LilvNodes* minor = lilv_plugin_get_value(plugin, n.minor_version);
    LilvNodes* micro = lilv_plugin_get_value(plugin, n.micro_version);
    std::string v;
    if (minor) {
        v = std::to_string(lilv_node_as_int(lilv_nodes_get_first(minor)));
        v += "." + std::to_string(micro ? lilv_node_as_int(lilv_nodes_get_first(micro)) : 0);
    }
    lilv_nodes_free(minor);
    lilv_nodes_free(micro);
    return v;
}

} // namespace

std::vector<std::string> find_bundles() {
    std::vector<fs::path> dirs;
    const char* lv2_path = std::getenv("LV2_PATH");
    for (auto& d : split_path(lv2_path ? lv2_path : PHOS_LV2_DEFAULT_PATH)) {
        dirs.push_back(std::move(d));
    }
    if (const char* extra = std::getenv("PHOSPHOR_LV2_PATH")) {
        for (auto& d : split_path(extra)) {
            dirs.push_back(std::move(d));
        }
    }
    std::vector<std::string> out;
    for (const auto& dir : dirs) {
        std::error_code ec;
        if (!fs::is_directory(dir, ec)) {
            continue;
        }
        if (describes_plugin(dir)) { // a bundle named directly
            out.push_back(dir.string());
            continue;
        }
        // Bundles are the folders in it with a manifest; the ".lv2" ending is customary, not required
        // (setBfree installs b_synth/ and b_whirl/).
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            if (it->is_directory(ec) && describes_plugin(it->path())) {
                out.push_back(it->path().string());
            }
        }
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

bool scan_bundle(const std::string& path, bool try_load, std::vector<PluginClass>& out, std::string& error) {
    auto& world = detail::World::get();
    const auto plugins = world.plugins_in(path);
    if (plugins.empty()) {
        error = "no plugin in this bundle";
        return false;
    }
    for (const LilvPlugin* plugin : plugins) {
        PluginClass c;
        c.id = lilv_node_as_uri(lilv_plugin_get_uri(plugin));
        if (LilvNode* name = lilv_plugin_get_name(plugin)) {
            c.name = lilv_node_as_string(name);
            lilv_node_free(name);
        }
        if (LilvNode* author = lilv_plugin_get_author_name(plugin)) {
            c.vendor = lilv_node_as_string(author);
            lilv_node_free(author);
        } else if (LilvNode* project = lilv_plugin_get_project(plugin)) {
            LilvNode* doap_name = lilv_new_uri(world.lilv(), LILV_NS_DOAP "name");
            if (LilvNode* pname = lilv_world_get(world.lilv(), project, doap_name, nullptr)) {
                c.vendor = lilv_node_as_string(pname);
                lilv_node_free(pname);
            }
            lilv_node_free(doap_name);
            lilv_node_free(project);
        }
        c.version = version_of(plugin);
        // The class from the plugin's own rdf:type (lv2:DelayPlugin -> "Delay"): lilv's class labels
        // need the lv2core specification bundle, which many systems do not install.
        std::string label;
        bool instrument_class = false;
        LilvNode* rdf_type = lilv_new_uri(world.lilv(), LILV_NS_RDF "type");
        if (LilvNodes* types = lilv_plugin_get_value(plugin, rdf_type)) {
            LILV_FOREACH (nodes, it, types) {
                const LilvNode* t = lilv_nodes_get(types, it);
                if (!lilv_node_is_uri(t)) {
                    continue;
                }
                const std::string uri = lilv_node_as_uri(t);
                const std::string prefix = LILV_NS_LV2;
                const std::string suffix = "Plugin";
                if (uri.rfind(prefix, 0) != 0 || uri.size() <= prefix.size() + suffix.size() ||
                    uri.compare(uri.size() - suffix.size(), suffix.size(), suffix) != 0) {
                    continue;
                }
                const std::string name = uri.substr(prefix.size(), uri.size() - prefix.size() - suffix.size());
                if (name == "Instrument") {
                    instrument_class = true;
                } else if (label.empty()) {
                    label = name;
                }
            }
            lilv_nodes_free(types);
        }
        lilv_node_free(rdf_type);

        // An instrument: its class says so, or it takes MIDI and no audio.
        std::vector<detail::Port> ports;
        std::string why;
        bool midi_in = false, audio_in = false;
        if (detail::read_ports(plugin, 48000.0, ports, why)) {
            for (const auto& p : ports) {
                midi_in = midi_in || (p.kind == detail::PortKind::AtomIn && p.midi);
                audio_in = audio_in || p.kind == detail::PortKind::AudioIn;
            }
        }
        c.instrument = instrument_class || (midi_in && !audio_in);
        c.categories = c.instrument ? "Instrument" : "Fx";
        if (!label.empty()) {
            c.categories += "|" + label;
        }
        bool loads = why.empty() && detail::missing_features(plugin).empty();
        if (why.empty() && !loads) {
            why = "needs " + detail::missing_features(plugin);
        }
        if (try_load && loads) {
            // Instantiate, activate and run one block of silence: a plugin that crashes here is
            // caught in the scan's child process.
            detail::Processor processor;
            loads = processor.init(plugin, 48000.0, {}, why);
            if (loads) {
                float l[256] = {}, r[256] = {}, il[256] = {}, ir[256] = {};
                const float* in[2] = {il, ir};
                float* outp[2] = {l, r};
                processor.process(c.instrument ? nullptr : in, outp, 256, {}, {}, engine::PluginTransport{});
            }
            // Its cleanup may never return (LSP 1.2.5 on aarch64): flagged, so PHOSPHOR never calls it.
            c.hangs_on_free = !processor.release_within(std::chrono::seconds(1));
        }
        c.loads = loads;
        c.error = why;
        out.push_back(std::move(c));
    }
    return true;
}

} // namespace phos::plugins::lv2
