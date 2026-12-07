#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <string>

#include "engine/plugin.h"
#include "plugins/catalog.h"

// The app's plugin host (M10, docs/plugins.md): makes engine::PluginInstance objects for the plugin
// references of a document, in the order the formats arrive (VST3, LV2, AU, CLAP). A format that is
// not built in, or a plugin that is not installed, gives a placeholder that keeps the reference and
// its state. UI thread only.
namespace phos::plugins {

class PluginHost final : public engine::PluginFactory {
public:
    PluginHost();
    ~PluginHost() override;

    std::shared_ptr<engine::PluginInstance> create(const model::PluginRef& ref, double sample_rate) override;

    // Formats this build can load, for Page X and PLUGINS ("VST3 LV2").
    std::string formats() const;

    // The catalog file (plugins.json in the settings folder); loaded when it exists.
    void set_catalog_file(const std::filesystem::path& file);
    const Catalog& catalog() const { return catalog_; }
    void set_catalog(Catalog catalog) { catalog_ = std::move(catalog); }

    // Scans every format's default folders with `run` (the child-process runner in the app) and saves
    // the catalog. `retry_blocked`: scan modules again that crashed an earlier scan.
    ScanReport scan(const ScanRunner& run, bool retry_blocked,
                    const std::function<void(const std::string&)>& progress = {});
    // The same on a copy of the catalog (any thread: the app's scan worker); install the result with
    // set_catalog() and save_catalog_file() on the UI thread.
    static ScanReport scan_catalog(Catalog& catalog, const ScanRunner& run, bool retry_blocked,
                                   const std::function<void(const std::string&)>& progress = {});
    void save_catalog_file() const;
    // The classes that loaded in the last scan, for Page X (sorted: instruments first, by name).
    std::vector<engine::PluginChoice> choices() const;

    // In this process: scan one module (the child side of `phosphor --scan-plugin`).
    static ScanResult scan_module(const std::string& format, const std::string& path);

    // The child process of a scan: scans `path` and writes the result as JSON to `out`. Exit code.
    static int scan_child_main(const std::string& format, const std::string& path, const std::string& out);

    // Why the last create() gave a placeholder ("" when it loaded).
    const std::string& last_error() const { return last_error_; }

private:
    Catalog catalog_;
    std::filesystem::path catalog_file_;
    std::string last_error_;
};

} // namespace phos::plugins
