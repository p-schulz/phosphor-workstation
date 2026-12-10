#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>

#include <lv2/buf-size/buf-size.h>
#include <lv2/core/lv2.h>
#include <lv2/log/log.h>
#include <lv2/options/options.h>
#include <lv2/parameters/parameters.h>
#include <lv2/state/state.h>
#include <lv2/urid/urid.h>
#include <lv2/worker/worker.h>

#include "plugins/lv2/lv2_processor.h"

namespace phos::plugins::lv2::detail {

namespace {

bool has(const LilvPlugin* plugin, const LilvPort* port, const LilvNode* property) {
    return lilv_port_has_property(plugin, port, property);
}

std::string node_string(LilvNode* n) {
    std::string s = n ? lilv_node_as_string(n) : "";
    lilv_node_free(n);
    return s;
}

} // namespace

std::string missing_features(const LilvPlugin* plugin) {
    static const std::set<std::string> features = {
        LV2_URID__map,       LV2_URID__unmap,           LV2_OPTIONS__options,       LV2_BUF_SIZE__boundedBlockLength,
        LV2_WORKER__schedule, LV2_LOG__log,             LV2_STATE__loadDefaultState, LV2_CORE__isLive,
        LV2_CORE__hardRTCapable, LV2_CORE__inPlaceBroken};
    static const std::set<std::string> options = {LV2_PARAMETERS__sampleRate, LV2_BUF_SIZE__minBlockLength,
                                                  LV2_BUF_SIZE__maxBlockLength, LV2_BUF_SIZE__nominalBlockLength,
                                                  LV2_BUF_SIZE__sequenceSize};
    std::string missing;
    LilvNodes* required = lilv_plugin_get_required_features(plugin);
    LILV_FOREACH (nodes, it, required) {
        const std::string uri = lilv_node_as_uri(lilv_nodes_get(required, it));
        if (!features.count(uri)) {
            missing += (missing.empty() ? "" : " ") + uri;
        }
    }
    lilv_nodes_free(required);
    LilvNodes* opts = lilv_plugin_get_value(plugin, World::get().nodes().required_option);
    LILV_FOREACH (nodes, it, opts) {
        const std::string uri = lilv_node_as_uri(lilv_nodes_get(opts, it));
        if (!options.count(uri)) {
            missing += (missing.empty() ? "" : " ") + uri;
        }
    }
    lilv_nodes_free(opts);
    return missing;
}

bool read_ports(const LilvPlugin* plugin, double rate, std::vector<Port>& ports, std::string& error) {
    World& world = World::get();
    const Nodes& n = world.nodes();
    const std::uint32_t count = lilv_plugin_get_num_ports(plugin);
    ports.assign(count, Port{});
    std::vector<float> mins(count), maxs(count), defs(count);
    lilv_plugin_get_port_ranges_float(plugin, mins.data(), maxs.data(), defs.data());
    for (std::uint32_t i = 0; i < count; ++i) {
        const LilvPort* lp = lilv_plugin_get_port_by_index(plugin, i);
        Port& p = ports[i];
        p.symbol = lilv_node_as_string(lilv_port_get_symbol(plugin, lp));
        p.name = node_string(lilv_port_get_name(plugin, lp));
        const bool input = lilv_port_is_a(plugin, lp, n.input_port);
        const bool output = lilv_port_is_a(plugin, lp, n.output_port);
        if (lilv_port_is_a(plugin, lp, n.audio_port)) {
            p.kind = input ? PortKind::AudioIn : PortKind::AudioOut;
        } else if (lilv_port_is_a(plugin, lp, n.control_port)) {
            p.kind = input ? PortKind::ControlIn : PortKind::ControlOut;
        } else if (lilv_port_is_a(plugin, lp, n.cv_port)) {
            p.kind = input ? PortKind::CvIn : PortKind::CvOut;
        } else if (lilv_port_is_a(plugin, lp, n.atom_port)) {
            p.kind = input ? PortKind::AtomIn : PortKind::AtomOut;
            p.midi = lilv_port_supports_event(plugin, lp, n.midi_event);
            p.time = lilv_port_supports_event(plugin, lp, n.time_position);
        }
        if (p.kind == PortKind::Unused || (!input && !output)) {
            p.kind = PortKind::Unused;
            if (!has(plugin, lp, n.connection_optional)) {
                error = "port " + p.symbol + " has a type PHOSPHOR does not connect";
                return false;
            }
            continue;
        }
        if (p.kind == PortKind::ControlIn || p.kind == PortKind::ControlOut) {
            const float scale = has(plugin, lp, n.sample_rate) ? static_cast<float>(rate) : 1.0f;
            p.min = std::isnan(mins[i]) ? 0.0f : mins[i] * scale;
            p.max = std::isnan(maxs[i]) ? 1.0f : maxs[i] * scale;
            if (p.max < p.min) {
                std::swap(p.min, p.max);
            }
            p.def = std::isnan(defs[i]) ? p.min : std::clamp(defs[i] * scale, p.min, p.max);
            p.integer = has(plugin, lp, n.integer);
            p.toggled = has(plugin, lp, n.toggled);
            p.logarithmic = has(plugin, lp, n.logarithmic) && p.min > 0.0f;
            p.hidden = has(plugin, lp, n.not_on_gui);
            if (has(plugin, lp, n.reports_latency)) {
                p.role = PortRole::Latency;
            }
            if (LilvNodes* d = lilv_port_get_value(plugin, lp, n.designation)) {
                LILV_FOREACH (nodes, it, d) {
                    const LilvNode* v = lilv_nodes_get(d, it);
                    if (lilv_node_equals(v, n.latency)) {
                        p.role = PortRole::Latency;
                    } else if (lilv_node_equals(v, n.freewheeling)) {
                        p.role = PortRole::Freewheel;
                    } else if (lilv_node_equals(v, n.enabled)) {
                        p.role = PortRole::Enabled;
                    }
                }
                lilv_nodes_free(d);
            }
            if (p.role == PortRole::Latency || p.role == PortRole::Freewheel) {
                p.hidden = true;
            }
            if (p.role == PortRole::Freewheel) {
                p.def = 0.0f;
            }
            if (LilvScalePoints* sp = lilv_port_get_scale_points(plugin, lp)) {
                LILV_FOREACH (scale_points, it, sp) {
                    const LilvScalePoint* s = lilv_scale_points_get(sp, it);
                    p.points.emplace_back(lilv_node_as_float(lilv_scale_point_get_value(s)),
                                          lilv_node_as_string(lilv_scale_point_get_label(s)));
                }
                lilv_scale_points_free(sp);
                std::sort(p.points.begin(), p.points.end());
                if (has(plugin, lp, n.enumeration)) {
                    p.list = p.points;
                }
            }
            if (LilvNodes* units = lilv_port_get_value(plugin, lp, n.unit)) {
                const LilvNode* u = lilv_nodes_get_first(units);
                if (LilvNode* sym = lilv_world_get(world.lilv(), u, n.unit_symbol, nullptr)) {
                    p.units = lilv_node_as_string(sym);
                    lilv_node_free(sym);
                }
                // units:coef has the symbol "" in the spec: fall back to the name, as without the spec
                if (p.units.empty() && lilv_node_is_uri(u)) { // units:db -> "db"
                    const std::string uri = lilv_node_as_uri(u);
                    p.units = uri.substr(uri.find_last_of("#/") + 1);
                }
                lilv_nodes_free(units);
            }
        }
        if (p.kind == PortKind::AtomIn || p.kind == PortKind::AtomOut) {
            std::size_t bytes = 32768; // enough for kPluginMaxEvents MIDI events and a position
            if (LilvNodes* min_size = lilv_port_get_value(plugin, lp, n.minimum_size)) {
                bytes = std::max(bytes, static_cast<std::size_t>(lilv_node_as_int(lilv_nodes_get_first(min_size))));
                lilv_nodes_free(min_size);
            }
            p.atom.assign((bytes + 7) / 8, 0);
        }
        if (p.kind == PortKind::AudioIn || p.kind == PortKind::AudioOut || p.kind == PortKind::CvIn ||
            p.kind == PortKind::CvOut) {
            p.audio.assign(engine::kPluginMaxBlock, 0.0f);
        }
    }
    return true;
}

float to_raw(const Port& p, double norm) {
    norm = std::clamp(norm, 0.0, 1.0);
    if (!p.list.empty()) {
        const auto i = static_cast<std::size_t>(std::lround(norm * static_cast<double>(p.list.size() - 1)));
        return p.list[i].first;
    }
    if (p.toggled) {
        return norm >= 0.5 ? p.max : p.min;
    }
    double raw = p.logarithmic ? p.min * std::pow(static_cast<double>(p.max) / p.min, norm)
                               : p.min + norm * (static_cast<double>(p.max) - p.min);
    if (p.integer) {
        raw = std::round(raw);
    }
    return std::clamp(static_cast<float>(raw), p.min, p.max);
}

double to_norm(const Port& p, float raw) {
    if (!p.list.empty()) {
        std::size_t best = 0;
        for (std::size_t i = 1; i < p.list.size(); ++i) {
            if (std::fabs(p.list[i].first - raw) < std::fabs(p.list[best].first - raw)) {
                best = i;
            }
        }
        return p.list.size() > 1 ? static_cast<double>(best) / static_cast<double>(p.list.size() - 1) : 0.0;
    }
    if (p.max <= p.min) {
        return 0.0;
    }
    if (p.toggled) {
        return raw > 0.5f * (p.min + p.max) ? 1.0 : 0.0;
    }
    const double v = std::clamp(raw, p.min, p.max);
    if (p.logarithmic) {
        return std::log(v / p.min) / std::log(static_cast<double>(p.max) / p.min);
    }
    return (v - p.min) / (static_cast<double>(p.max) - p.min);
}

std::string value_text(const Port& p, float raw) {
    for (const auto& [value, label] : p.points) {
        if (std::fabs(value - raw) < 1e-4f) {
            return label;
        }
    }
    if (p.toggled) {
        return raw > 0.5f * (p.min + p.max) ? "ON" : "OFF";
    }
    char buf[32];
    const double a = std::fabs(raw);
    if (p.integer) {
        std::snprintf(buf, sizeof buf, "%ld", std::lround(raw));
    } else {
        std::snprintf(buf, sizeof buf, a >= 100.0 ? "%.0f" : a >= 10.0 ? "%.1f" : "%.2f", static_cast<double>(raw));
    }
    return buf;
}

} // namespace phos::plugins::lv2::detail
