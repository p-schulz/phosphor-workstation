#include "plugins/vst3/vst3_module.h"

#include <map>
#include <memory>

#include "public.sdk/source/vst/hosting/hostclasses.h"

namespace phos::plugins::vst3 {

Steinberg::FUnknown* host_context() {
    // Created on first use and kept until exit: plugins may hold on to it.
    static Steinberg::IPtr<Steinberg::Vst::HostApplication> host =
        Steinberg::owned(new Steinberg::Vst::HostApplication);
    return host.get();
}

VST3::Hosting::Module::Ptr load_module(const std::string& path, std::string& error) {
    static std::map<std::string, std::weak_ptr<VST3::Hosting::Module>> modules;
    if (auto it = modules.find(path); it != modules.end()) {
        if (auto module = it->second.lock()) {
            return module;
        }
    }
    auto module = VST3::Hosting::Module::create(path, error);
    if (!module) {
        if (error.empty()) {
            error = "module does not load";
        }
        return nullptr;
    }
    module->getFactory().setHostContext(host_context());
    modules[path] = module;
    return module;
}

} // namespace phos::plugins::vst3
