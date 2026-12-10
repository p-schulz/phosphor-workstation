#include "plugins/plugin_host.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>

#include "plugins/lv2/lv2_plugin.h"
#include "plugins/vst3/vst3_plugin.h"

namespace phos::plugins {

PluginHost::PluginHost() = default;
PluginHost::~PluginHost() = default;

namespace {

bool built_in(const std::string& format) {
#if defined(PHOS_HAVE_VST3)
    if (format == "VST3") {
        return true;
    }
#endif
#if defined(PHOS_HAVE_LV2)
    if (format == "LV2") {
        return true;
    }
#endif
    (void)format;
    return false;
}

} // namespace

std::shared_ptr<engine::PluginInstance> PluginHost::create(const model::PluginRef& ref, double sample_rate) {
    last_error_.clear();
    std::unique_ptr<engine::PluginProcessor> processor;
    const CatalogModule* module = nullptr;
    const std::span<const std::uint8_t> state =
        ref.state ? std::span<const std::uint8_t>(*ref.state) : std::span<const std::uint8_t>();
    if (!built_in(ref.format)) {
        last_error_ = "format not built in: " + ref.format;
    } else if (catalog_.find(ref.format, ref.id, &module) == nullptr) {
        last_error_ = "not installed (or not scanned): " + ref.name;
    }
#if defined(PHOS_HAVE_VST3)
    else if (ref.format == "VST3") {
        processor = vst3::create(module->path, ref.id, sample_rate, state, last_error_);
    }
#endif
#if defined(PHOS_HAVE_LV2)
    else if (ref.format == "LV2") {
        const PluginClass* cls = catalog_.find(ref.format, ref.id);
        processor = lv2::create(module->path, ref.id, sample_rate, state, cls && cls->hangs_on_free, last_error_);
    }
#endif
    // A missing or failing plugin is a placeholder: silent as an instrument, transparent as an
    // effect, its reference and state kept for the next save.
    return std::make_shared<engine::PluginInstance>(ref, std::move(processor));
}

std::string PluginHost::formats() const {
    std::string out;
#if defined(PHOS_HAVE_VST3)
    out += "VST3";
#endif
#if defined(PHOS_HAVE_LV2)
    out += out.empty() ? "LV2" : " LV2";
#endif
    return out;
}

void PluginHost::set_catalog_file(const std::filesystem::path& file) {
    catalog_file_ = file;
    load_catalog(file, catalog_, nullptr);
}

ScanReport PluginHost::scan_catalog(Catalog& catalog, const ScanRunner& run, bool retry_blocked,
                                    const std::function<void(const std::string&)>& progress) {
    ScanReport total;
    auto add = [&](const ScanReport& r) {
        total.scanned += r.scanned;
        total.kept += r.kept;
        total.failed += r.failed;
        total.blocked += r.blocked;
        total.classes += r.classes;
    };
#if defined(PHOS_HAVE_VST3)
    add(scan_modules(catalog, "VST3", vst3::find_modules(), run, retry_blocked, progress));
#endif
#if defined(PHOS_HAVE_LV2)
    add(scan_modules(catalog, "LV2", lv2::find_bundles(), run, retry_blocked, progress));
#endif
    (void)catalog;
    (void)run;
    (void)retry_blocked;
    (void)progress;
    (void)add;
    return total;
}

ScanReport PluginHost::scan(const ScanRunner& run, bool retry_blocked,
                            const std::function<void(const std::string&)>& progress) {
    const ScanReport report = scan_catalog(catalog_, run, retry_blocked, progress);
    save_catalog_file();
    return report;
}

void PluginHost::save_catalog_file() const {
    if (!catalog_file_.empty()) {
        save_catalog(catalog_file_, catalog_, nullptr);
    }
}

std::vector<engine::PluginChoice> PluginHost::choices() const {
    std::vector<engine::PluginChoice> out;
    for (const auto& m : catalog_.modules) {
        if (m.status != ModuleStatus::Ok) {
            continue;
        }
        for (const auto& c : m.classes) {
            if (c.loads) {
                out.push_back({m.format, c.id, c.name, c.vendor, c.version, c.categories, c.instrument});
            }
        }
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
        return a.instrument != b.instrument ? a.instrument : a.name < b.name;
    });
    return out;
}

ScanResult PluginHost::scan_module(const std::string& format, const std::string& path) {
    ScanResult r;
#if defined(PHOS_HAVE_VST3)
    if (format == "VST3") {
        r.ok = vst3::scan_module(path, true, r.classes, r.error);
        return r;
    }
#endif
#if defined(PHOS_HAVE_LV2)
    if (format == "LV2") {
        r.ok = lv2::scan_bundle(path, true, r.classes, r.error);
        return r;
    }
#endif
    (void)path;
    r.error = "format not built in: " + format;
    return r;
}

int PluginHost::scan_child_main(const std::string& format, const std::string& path, const std::string& out) {
    const ScanResult r = scan_module(format, path);
    bool ok = false;
    {
        std::ofstream file(out, std::ios::trunc);
        file << scan_result_json(r) << '\n';
        ok = static_cast<bool>(file);
    }
    // No static destructors: a plugin's cleanup that never returned may still run on a helper
    // thread (LV2 scan), and unloading modules under it would crash the child after its result.
    std::_Exit(ok ? 0 : 1);
}

} // namespace phos::plugins
