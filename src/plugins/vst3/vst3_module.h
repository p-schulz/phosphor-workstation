#pragma once

#include <string>

#include "public.sdk/source/vst/hosting/module.h"

// Loaded VST3 modules and the host context (UI thread). Internal to src/plugins/vst3/.
namespace phos::plugins::vst3 {

// The module at `path`, loaded once and shared while instances of it exist (a second load of the same
// bundle would call its entry function again). nullptr and `error` when it does not load.
VST3::Hosting::Module::Ptr load_module(const std::string& path, std::string& error);

// PHOSPHOR's IHostApplication, given to every factory and component.
Steinberg::FUnknown* host_context();

} // namespace phos::plugins::vst3
