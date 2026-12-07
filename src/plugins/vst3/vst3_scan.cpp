#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <system_error>

#include "plugins/vst3/vst3_module.h"
#include "plugins/vst3/vst3_plugin.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"

namespace phos::plugins::vst3 {

namespace fs = std::filesystem;

std::vector<std::string> find_modules() {
    std::vector<std::string> out = VST3::Hosting::Module::getModulePaths();
    if (const char* extra = std::getenv("PHOSPHOR_VST3_PATH")) {
        std::string list = extra;
        std::size_t start = 0;
        while (start <= list.size()) {
            const std::size_t end = std::min(list.find(':', start), list.size());
            const fs::path dir = list.substr(start, end - start);
            start = end + 1;
            std::error_code ec;
            if (dir.empty() || !fs::is_directory(dir, ec)) {
                continue;
            }
            if (dir.extension() == ".vst3") {
                out.push_back(dir.string());
                continue;
            }
            for (fs::recursive_directory_iterator it(dir, ec), end_it; !ec && it != end_it; it.increment(ec)) {
                if (it->path().extension() == ".vst3") {
                    out.push_back(it->path().string());
                    it.disable_recursion_pending(); // a bundle is one module
                }
            }
        }
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

bool scan_module(const std::string& path, bool try_load, std::vector<ClassEntry>& out, std::string& error) {
    auto module = load_module(path, error);
    if (!module) {
        return false;
    }
    for (const auto& info : module->getFactory().classInfos()) {
        if (info.category() != kVstAudioEffectClass) {
            continue; // controllers and other classes of the module
        }
        ClassEntry e;
        e.id = info.ID().toString();
        e.name = info.name();
        e.vendor = info.vendor().empty() ? module->getFactory().info().vendor() : info.vendor();
        e.version = info.version();
        e.categories = info.subCategoriesString();
        const auto& subs = info.subCategories();
        e.instrument = std::find(subs.begin(), subs.end(), std::string("Instrument")) != subs.end();
        if (try_load) {
            std::string why;
            e.loads = create(path, e.id, 48000.0, {}, why) != nullptr;
            e.error = why;
        }
        out.push_back(std::move(e));
    }
    return true;
}

} // namespace phos::plugins::vst3
