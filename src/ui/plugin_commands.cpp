// External plugins on the command line (M10 P3, docs/plugins.md §5.3). Document edits (a plugin
// into an instrument or an effect slot) are one undo step each; parameter values are the plugin's
// own state, read when the project is saved.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "core/text.h"
#include "ui/song_commands.h"

namespace phos::ui {

namespace {

bool contains(const std::string& hay, const std::string& needle) { return hay.find(needle) != std::string::npos; }

// The catalog entry `query` names: an exact name (any case), else the only name containing it.
// `kind`: 1 = instruments only, 2 = effects only, 0 = either.
const engine::PluginChoice* find_choice(const std::vector<engine::PluginChoice>& catalog, const std::string& query,
                                        int kind, std::string& error) {
    const std::string q = to_upper(query);
    std::vector<const engine::PluginChoice*> hits;
    for (const auto& c : catalog) {
        const bool fits = kind == 0 || (kind == 1) == c.instrument;
        if (!fits) {
            continue;
        }
        if (to_upper(c.name) == q) {
            return &c;
        }
        if (contains(to_upper(c.name), q)) {
            hits.push_back(&c);
        }
    }
    if (hits.size() == 1) {
        return hits[0];
    }
    if (hits.empty()) {
        error = "NO " +
                std::string(kind == 1   ? "INSTRUMENT "
                            : kind == 2 ? "EFFECT "
                                        : "") +
                "PLUGIN NAMED " + q + " (PLUGINS LISTS THEM)";
    } else {
        error = std::to_string(hits.size()) + " PLUGINS MATCH " + q + ": " + to_upper(hits[0]->name) + ", " +
                to_upper(hits[1]->name) + (hits.size() > 2 ? ", ..." : "");
    }
    return nullptr;
}

model::PluginRef make_ref(const model::Document& doc, const engine::PluginChoice& c) {
    model::PluginRef r;
    r.uid = model::next_plugin_uid(doc.plugins);
    r.format = c.format;
    r.id = c.id;
    r.name = c.name;
    r.vendor = c.vendor;
    r.version = c.version;
    return r;
}

std::optional<double> number(const std::string& s) {
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (end == s.c_str() || *end != '\0' || !std::isfinite(v)) {
        return std::nullopt;
    }
    return v;
}

// PLUGIN PARAM <N|NAME> <0-100|TEXT>
std::optional<std::string> param_command(Ui& ui, const Command& cmd) {
    const std::uint32_t uid = shown_plugin(ui);
    engine::PluginInstance* inst = uid ? ui.app().plugin_instance(uid) : nullptr;
    if (!inst || !inst->loaded()) {
        ui.message(uid ? "PLUGIN NOT LOADED" : "NO PLUGIN: PLUGIN <NAME> LOADS ONE", true);
        return std::string{};
    }
    const auto& params = inst->processor()->params();
    if (cmd.args.size() < 3) {
        ui.message("PLUGIN PARAM <1-" + std::to_string(params.size()) + "|NAME> <0-100|VALUE>", true);
        return std::string{};
    }
    const engine::PluginParamInfo* p = nullptr;
    if (const auto n = number(cmd.args[1]); n && *n >= 1 && *n <= static_cast<double>(params.size())) {
        p = &params[static_cast<std::size_t>(*n) - 1];
    } else {
        const std::string q = to_upper(cmd.args[1]);
        for (const auto& info : params) {
            if (to_upper(info.name) == q || (!p && to_upper(info.name).rfind(q, 0) == 0)) {
                p = &info;
            }
        }
    }
    if (!p) {
        ui.message("NO PARAMETER " + to_upper(cmd.args[1]), true);
        return std::string{};
    }
    if (p->read_only) {
        ui.message(to_upper(p->name) + " IS READ-ONLY", true);
        return std::string{};
    }
    std::string value_arg;
    for (std::size_t k = 2; k < cmd.args.size(); ++k) {
        value_arg += (k > 2 ? " " : "") + cmd.args[k];
    }
    double value = -1.0;
    if (const auto n = number(value_arg)) {
        value = std::clamp(*n / 100.0, 0.0, 1.0);
    } else if (p->steps > 0) { // a list: its entries by name
        for (int k = 0; k <= p->steps; ++k) {
            const double v = static_cast<double>(k) / p->steps;
            if (to_upper(inst->processor()->param_text(p->id, v)) == to_upper(value_arg)) {
                value = v;
            }
        }
    }
    if (value < 0.0) {
        ui.message("PLUGIN PARAM: VALUE 0-100" + std::string(p->steps > 0 ? " OR AN ENTRY OF THE LIST" : ""), true);
        return std::string{};
    }
    if (p->steps > 0) {
        value = std::round(value * p->steps) / p->steps;
    }
    inst->set_param(p->id, value);
    ui.app().workspace().note_outside_edit();
    std::string text = inst->processor()->param_text(p->id, value);
    if (text.empty()) {
        text = std::to_string(static_cast<int>(std::lround(value * 100.0)));
    }
    return to_upper(p->name) + " " + to_upper(text);
}

} // namespace

std::uint32_t shown_plugin(const Ui& ui) {
    const model::Document& doc = ui.app().workspace().doc();
    const auto used = model::used_plugins(doc);
    if (ui.plugin_view() != 0 && std::find(used.begin(), used.end(), ui.plugin_view()) != used.end()) {
        return ui.plugin_view();
    }
    if (const auto& inst = doc.current_instrument(); inst.kind == model::InstrumentKind::Plugin && inst.plugin) {
        return inst.plugin;
    }
    return used.empty() ? 0 : used.front();
}

std::string plugin_place(const model::Document& doc, std::uint32_t uid) {
    char buf[48];
    for (int i = 0; i < model::kInstruments; ++i) {
        const auto& inst = doc.instruments[static_cast<std::size_t>(i)];
        if (inst.kind == model::InstrumentKind::Plugin && inst.plugin == uid) {
            std::snprintf(buf, sizeof buf, "INSTRUMENT %02d", i + 1);
            return buf;
        }
    }
    for (int t = 0; t < model::kTracks; ++t) {
        for (int k = 0; k < 2; ++k) {
            const auto& s = doc.song.tracks[static_cast<std::size_t>(t)].inserts[static_cast<std::size_t>(k)];
            if (s.type == model::FxType::Plugin && s.plugin == uid) {
                return std::string("TRACK ") + model::track_label(t) + " INSERT " + std::to_string(k + 1);
            }
        }
    }
    for (int k = 0; k < 2; ++k) {
        if (doc.song.returns[static_cast<std::size_t>(k)].type == model::FxType::Plugin &&
            doc.song.returns[static_cast<std::size_t>(k)].plugin == uid) {
            return std::string("RETURN ") + static_cast<char>('A' + k);
        }
        if (doc.song.master_fx[static_cast<std::size_t>(k)].type == model::FxType::Plugin &&
            doc.song.master_fx[static_cast<std::size_t>(k)].plugin == uid) {
            return "MASTER INSERT " + std::to_string(k + 1);
        }
    }
    return "UNUSED";
}

std::optional<std::string> run_plugin_command(Ui& ui, const Command& cmd) {
    AppContext& app = ui.app();
    model::Workspace& ws = app.workspace();
    auto err = [&](std::string text) {
        ui.message(std::move(text), true);
        return std::optional<std::string>(std::string{});
    };

    if (cmd.verb == "PLUGINS") {
        if (cmd.arg_is(0, "SCAN") || cmd.arg_is(0, "RESCAN")) {
            return std::nullopt; // the host scans
        }
        ui.go_to_page("X");
        ui.show_view("BROWSE");
        const auto& cat = app.plugin_catalog();
        const auto inst = std::count_if(cat.begin(), cat.end(), [](const auto& c) { return c.instrument; });
        if (app.plugin_formats().empty()) {
            return std::string("THIS BUILD HOSTS NO PLUGINS");
        }
        return std::to_string(cat.size()) + " PLUGINS (" + std::to_string(inst) + " INSTRUMENTS, " +
               std::to_string(static_cast<long>(cat.size()) - inst) + " EFFECTS), " + app.plugin_formats();
    }
    if (cmd.verb == "FX" && cmd.args.size() >= 2 && cmd.arg_is(1, "PLUGIN")) {
        if (cmd.args.size() < 3) {
            return err("FX 1|2|M1|M2|RA|RB PLUGIN <NAME>");
        }
        std::string name;
        for (std::size_t k = 2; k < cmd.args.size(); ++k) {
            name += (k > 2 ? " " : "") + cmd.args[k];
        }
        std::string error;
        const engine::PluginChoice* c = find_choice(app.plugin_catalog(), name, 2, error);
        if (!c) {
            return err(error);
        }
        model::Document doc = ws.doc();
        model::Song& s = doc.song;
        const std::string w = to_upper(cmd.args[0]);
        model::FxSlot* slot = nullptr;
        std::string label;
        if (w == "1" || w == "2") {
            slot = &s.tracks[static_cast<std::size_t>(s.current_track)].inserts[static_cast<std::size_t>(w[0] - '1')];
            label = std::string("TRACK ") + model::track_label(s.current_track) + " INSERT " + w;
        } else if (w == "M1" || w == "M2") {
            slot = &s.master_fx[static_cast<std::size_t>(w[1] - '1')];
            label = "MASTER INSERT " + w.substr(1);
        } else if (w == "RA" || w == "RB") {
            slot = &s.returns[static_cast<std::size_t>(w[1] - 'A')];
            label = std::string("RETURN ") + w[1];
        } else {
            return err("FX 1|2|M1|M2|RA|RB PLUGIN <NAME>");
        }
        const model::PluginRef ref = make_ref(doc, *c);
        doc.plugins.push_back(ref);
        *slot = model::make_fx(model::FxType::Plugin);
        slot->plugin = ref.uid;
        model::prune_plugins(doc);
        ws.set_document(std::move(doc), "FX PLUGIN");
        ui.set_plugin_view(ref.uid);
        return label + ": " + to_upper(c->name);
    }
    if (cmd.verb != "PLUGIN") {
        return std::nullopt;
    }
    if (cmd.args.empty()) {
        ui.go_to_page("X");
        ui.show_view("PARAMS");
        return std::string{};
    }
    if (cmd.arg_is(0, "PARAM") || cmd.arg_is(0, "P")) {
        return param_command(ui, cmd);
    }
    if (cmd.arg_is(0, "NEXT") || cmd.arg_is(0, "PREV")) {
        const auto used = model::used_plugins(ws.doc());
        if (used.empty()) {
            return err("THE PROJECT USES NO PLUGINS");
        }
        const auto at = std::find(used.begin(), used.end(), shown_plugin(ui)) - used.begin();
        const auto n = static_cast<long>(used.size());
        const long next = ((at + (cmd.arg_is(0, "NEXT") ? 1 : -1)) % n + n) % n;
        ui.set_plugin_view(used[static_cast<std::size_t>(next)]);
        const model::PluginRef* r = model::find_plugin(ws.doc().plugins, used[static_cast<std::size_t>(next)]);
        return to_upper(r ? r->name : "") + " (" + plugin_place(ws.doc(), used[static_cast<std::size_t>(next)]) + ")";
    }
    // PLUGIN <NAME>: an instrument plugin into the current instrument.
    std::string error;
    const engine::PluginChoice* c = find_choice(app.plugin_catalog(), cmd.joined_args(), 1, error);
    if (!c) {
        std::string fx_error;
        if (find_choice(app.plugin_catalog(), cmd.joined_args(), 2, fx_error)) {
            return err("AN EFFECT: FX 1|2|M1|M2|RA|RB PLUGIN " + to_upper(cmd.joined_args()));
        }
        return err(error);
    }
    model::Document doc = ws.doc();
    const model::PluginRef ref = make_ref(doc, *c);
    doc.plugins.push_back(ref);
    model::Instrument inst = model::make_instrument(model::InstrumentKind::Plugin, to_upper(c->name).substr(0, 16));
    inst.plugin = ref.uid;
    doc.current_instrument() = std::move(inst);
    model::prune_plugins(doc);
    ws.set_document(std::move(doc), "PLUGIN");
    ui.set_plugin_view(ref.uid);
    char buf[96];
    std::snprintf(buf, sizeof buf, "INSTRUMENT %02d: %s", ws.doc().current + 1, to_upper(c->name).c_str());
    return std::string(buf);
}

} // namespace phos::ui
