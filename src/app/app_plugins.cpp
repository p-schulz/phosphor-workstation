// External plugins in the app (M10, docs/plugins.md): the catalog for Page X, the scan in the
// background (`PLUGINS RESCAN`, each module in a child process), and the per-frame idle call that
// keeps the plugins' UI side in step with the audio thread.

#include <cstdio>

#include "app/app.h"
#include "core/text.h"
#include "platform/paths.h"

namespace phos::app {

void App::init_plugins() {
    builder_.set_plugin_factory(&plugin_host_);
    plugin_host_.set_catalog_file(config_dir_ / "plugins.json"); // from the last scan
    plugin_choices_ = plugin_host_.choices();
}

void App::update_plugins() {
    if (plugin_scan_job_.valid() && plugin_scan_job_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        PluginScan scan = plugin_scan_job_.get();
        plugin_host_.set_catalog(std::move(scan.catalog));
        plugin_host_.save_catalog_file();
        plugin_choices_ = plugin_host_.choices();
        plugin_scan_status_.clear();
        // Plugins that were missing may load now: the next snapshot tries them again.
        builder_.drop_placeholders();
        published_revision_ = ~std::uint64_t{0};
        char buf[128];
        std::snprintf(buf, sizeof buf, "PLUGINS: %zu LOAD; %d SCANNED, %d UNCHANGED, %d FAILED, %d BLOCKED",
                      plugin_choices_.size(), scan.report.scanned, scan.report.kept, scan.report.failed,
                      scan.report.blocked);
        ui_->message(buf, scan.report.blocked > 0 || scan.report.failed > 0);
    }
    for (const auto uid : model::used_plugins(workspace_.doc())) {
        if (engine::PluginInstance* p = builder_.plugin_instance(uid); p && p->loaded()) {
            p->processor()->idle();
        }
    }
}

std::optional<std::string> App::plugin_command(const ui::Command& command) {
    if (command.verb != "PLUGINS" || !(command.arg_is(0, "RESCAN") || command.arg_is(0, "SCAN"))) {
        return std::nullopt;
    }
    if (plugin_host_.formats().empty()) {
        return std::string("ERROR: THIS BUILD HOSTS NO PLUGINS");
    }
    if (plugin_scan_job_.valid()) {
        return "ERROR: BUSY: " + plugin_scan_status_;
    }
#if defined(_WIN32)
    const auto exe = platform::exe_dir() / "phosphor.exe";
#else
    const auto exe = platform::exe_dir() / "phosphor";
#endif
    const bool retry = command.arg_is(0, "RESCAN"); // SCAN keeps blocked modules blocked
    plugin_scan_status_ = "SCANNING PLUGINS";
    plugin_scan_job_ =
        std::async(std::launch::async, [catalog = plugin_host_.catalog(), exe, dir = config_dir_, retry]() mutable {
            PluginScan scan;
            scan.catalog = std::move(catalog);
            scan.report = plugins::PluginHost::scan_catalog(scan.catalog,
                                                            plugins::child_runner(exe.string(), dir / "scan"), retry);
            return scan;
        });
    return std::string("SCANNING PLUGINS IN THE BACKGROUND (EACH IN ITS OWN PROCESS)");
}

} // namespace phos::app
