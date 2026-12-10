#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "plugins/plugin_class.h"

// The plugin catalog (M10, docs/plugins.md §5): what the last scan found, kept in plugins.json in the
// settings folder. A module is scanned again only when its files changed; one that crashed or hung
// the scan stays blocked until a rescan with `retry_blocked`. UI thread.
namespace phos::plugins {

enum class ModuleStatus { Ok, Failed, Blocked };

struct CatalogModule {
    std::string format; // "VST3", "LV2"
    std::string path; // VST3: the .vst3 bundle; LV2: the .lv2 bundle folder
    std::int64_t stamp = 0; // newest modification time of the module's files
    ModuleStatus status = ModuleStatus::Ok;
    std::string error;
    std::vector<PluginClass> classes;
};

struct Catalog {
    std::vector<CatalogModule> modules;

    // The class with `id` in `format`, and its module; nullptr when the catalog has none.
    const PluginClass* find(const std::string& format, const std::string& id,
                            const CatalogModule** module = nullptr) const;
};

bool load_catalog(const std::filesystem::path& file, Catalog& out, std::string* error);
bool save_catalog(const std::filesystem::path& file, const Catalog& catalog, std::string* error);

// What one module's scan gave: the classes, or the reason it failed; `crashed` when the module took
// the scanning process down or did not finish in time.
struct ScanResult {
    bool ok = false;
    bool crashed = false;
    std::string error;
    std::vector<PluginClass> classes;
};
using ScanRunner = std::function<ScanResult(const std::string& format, const std::string& path)>;

struct ScanReport {
    int scanned = 0; // modules (re)scanned now
    int kept = 0;    // unchanged since the last scan
    int failed = 0;
    int blocked = 0;
    int classes = 0; // usable plugin classes in the catalog after the scan
};

// Updates `catalog` for `paths` of `format`: new or changed modules go through `run`, modules no longer
// present are dropped. `progress` (may be empty) sees each module before it is scanned.
ScanReport scan_modules(Catalog& catalog, const std::string& format, const std::vector<std::string>& paths,
                        const ScanRunner& run, bool retry_blocked,
                        const std::function<void(const std::string&)>& progress = {});

// The modification stamp scan_modules compares (newest file time in a bundle); 0 when missing.
std::int64_t module_stamp(const std::string& path);

// Scan result <-> the JSON the child process writes (`phosphor --scan-plugin <path> --out <file>`).
std::string scan_result_json(const ScanResult& result);
bool scan_result_from_json(const std::string& text, ScanResult& out);

// Runs `argv` (argv[0]: executable path) as a child process and waits up to `timeout_ms`; kills it on
// timeout. The exit code, or -1 when it crashed, timed out or did not start.
int run_child(const std::vector<std::string>& argv, int timeout_ms);

// The runner the app uses: `exe --scan-plugin <path> --format <format> --out <tmp>` in a child process.
// The timeout is per module: an LV2 bundle can hold over a hundred plugins (LSP 1.2.5: 134, 45 s on a
// Raspberry Pi 5), so a hung module costs up to three minutes once before it is blocked.
ScanRunner child_runner(const std::string& exe, const std::filesystem::path& tmp_dir, int timeout_ms = 180000);

} // namespace phos::plugins
