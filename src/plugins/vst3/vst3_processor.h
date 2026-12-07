#pragma once

#include <array>
#include <bitset>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "core/spsc_ring.h"
#include "plugins/vst3/vst3_module.h"
#include "plugins/vst3/vst3_param_changes.h"
#include "plugins/vst3/vst3_plugin.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "pluginterfaces/vst/vstspeaker.h"
#include "public.sdk/source/vst/hosting/eventlist.h"

// The VST3 processor behind vst3::create (internal to src/plugins/vst3/): lifecycle and audio in
// vst3_plugin.cpp, MIDI, parameters and state in vst3_processor.cpp.
namespace phos::plugins::vst3::detail {

using namespace Steinberg;
using namespace Steinberg::Vst;

// A VST3 string (UTF-16) for PHOSPHOR's ASCII font: other characters become '?'.
std::string narrow(const TChar* s);
// The plugin's calls back to the host from the controller (edits from its own editor, which
// PHOSPHOR does not open yet; restart requests). Not reference counted: owned by the Processor.
class ComponentHandler final : public IComponentHandler {
public:
    tresult PLUGIN_API beginEdit(ParamID) override { return kResultOk; }
    tresult PLUGIN_API performEdit(ParamID, ParamValue) override { return kResultOk; }
    tresult PLUGIN_API endEdit(ParamID) override { return kResultOk; }
    tresult PLUGIN_API restartComponent(int32) override { return kResultOk; }
    tresult PLUGIN_API queryInterface(const TUID query, void** obj) override {
        QUERY_INTERFACE(query, obj, FUnknown::iid, IComponentHandler)
        QUERY_INTERFACE(query, obj, IComponentHandler::iid, IComponentHandler)
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return 1; }
    uint32 PLUGIN_API release() override { return 1; }
};

// One audio bus: channel buffers sized for kPluginMaxBlock, and the pointers the plugin sees.
struct Bus {
    std::vector<std::vector<float>> channels;
    std::vector<float*> pointers;
    void resize(int count) {
        channels.assign(static_cast<std::size_t>(std::max(count, 0)), std::vector<float>(engine::kPluginMaxBlock));
        pointers.clear();
        for (auto& c : channels) {
            pointers.push_back(c.data());
        }
    }
};

constexpr int kMidiChannels = 16;
constexpr int kMappedControllers = kPitchBend + 1; // CC 0..127, channel pressure, pitch bend

class Processor final : public engine::PluginProcessor {
public:
    explicit Processor(VST3::Hosting::Module::Ptr module) : module_(std::move(module)) {}
    ~Processor() override { shutdown(); }
    Processor(const Processor&) = delete;
    Processor& operator=(const Processor&) = delete;

    bool init(const VST3::UID& cid, double rate, std::span<const std::uint8_t> state, std::string& error);
    void process(const float* const* in, float* const* out, std::uint32_t frames,
                 std::span<const engine::PluginEvent> events, std::span<const engine::PluginParam> params,
                 const engine::PluginTransport& transport) noexcept override;
    std::uint32_t latency_frames() const noexcept override { return latency_; }
    std::vector<std::uint8_t> save_state() override;
    const std::vector<engine::PluginParamInfo>& params() const override { return params_; }
    double param_value(std::uint32_t id) const override {
        return controller_ ? controller_->getParamNormalized(id) : 0.0;
    }
    std::string param_text(std::uint32_t id, double value) const override;
    void set_param_value(std::uint32_t id, double value) override {
        if (controller_) {
            controller_->setParamNormalized(id, value);
        }
    }
    void idle() override;

private:
    bool restore(std::span<const std::uint8_t> state);
    bool setup_buses(double rate, std::string& error);
    void build_midi_map();
    void shutdown();
    void midi_event(const engine::PluginEvent& e) noexcept;

    VST3::Hosting::Module::Ptr module_;
    IPtr<IComponent> component_;
    IPtr<IAudioProcessor> processor_;
    IPtr<IEditController> controller_;
    IPtr<IConnectionPoint> component_cp_;
    IPtr<IConnectionPoint> controller_cp_;
    bool single_ = false;      // component and controller are one object
    bool initialized_ = false; // component initialize()d
    bool active_ = false;
    ComponentHandler handler_;

    std::vector<Bus> in_buses_;
    std::vector<Bus> out_buses_;
    std::vector<AudioBusBuffers> in_buffers_;
    std::vector<AudioBusBuffers> out_buffers_;
    int main_in_ = -1;
    int main_out_ = -1;
    bool has_events_ = false;

    EventList events_{static_cast<int32>(engine::kPluginMaxEvents)};
    ParamChanges in_params_;
    ParamChanges out_params_;
    ProcessContext context_{};
    std::array<std::array<ParamID, kMappedControllers>, kMidiChannels> midi_map_{};
    ParamID program_param_ = kNoParamId; // the parameter flagged kIsProgramChange (MIDI program change)
    int32 program_steps_ = 0;
    std::vector<engine::PluginParamInfo> params_;
    // Audio -> UI: parameter values the processor saw change (MIDI-mapped controllers, its output
    // parameters), handed to the controller by idle().
    SpscRing<engine::PluginParam, 512> ui_updates_;
    std::array<std::bitset<128>, kMidiChannels> held_{};
    std::uint32_t latency_ = 0;
};

} // namespace phos::plugins::vst3::detail
