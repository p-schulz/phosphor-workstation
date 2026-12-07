#include "plugins/vst3/vst3_plugin.h"

#include <algorithm>

#include "plugins/vst3/vst3_processor.h"

namespace phos::plugins::vst3 {

namespace detail {

bool Processor::init(const VST3::UID& cid, double rate, std::span<const std::uint8_t> state, std::string& error) {
    const auto& factory = module_->getFactory();
    component_ = factory.createInstance<IComponent>(cid);
    if (!component_) {
        error = "no component for this class";
        return false;
    }
    if (component_->initialize(host_context()) != kResultOk) {
        error = "component does not initialise";
        return false;
    }
    initialized_ = true;
    processor_ = FUnknownPtr<IAudioProcessor>(component_);
    if (!processor_) {
        error = "component has no audio processor";
        return false;
    }
    if (auto single = FUnknownPtr<IEditController>(component_)) {
        controller_ = single;
        single_ = true;
    } else if (TUID ccid{}; component_->getControllerClassId(ccid) == kResultTrue) {
        controller_ = factory.createInstance<IEditController>(VST3::UID::fromTUID(ccid));
        if (controller_ && controller_->initialize(host_context()) != kResultOk) {
            controller_ = nullptr;
        }
    }
    if (controller_) {
        controller_->setComponentHandler(&handler_);
        if (!single_) {
            component_cp_ = FUnknownPtr<IConnectionPoint>(component_);
            controller_cp_ = FUnknownPtr<IConnectionPoint>(controller_);
            if (component_cp_ && controller_cp_) {
                component_cp_->connect(controller_cp_);
                controller_cp_->connect(component_cp_);
            }
        }
    }
    if (!setup_buses(rate, error)) {
        return false;
    }
    if (!restore(state)) {
        error = "state does not restore";
        return false;
    }
    build_midi_map();
    if (component_->setActive(true) != kResultOk) {
        error = "component does not activate";
        return false;
    }
    active_ = true;
    processor_->setProcessing(true); // kNotImplemented is allowed
    latency_ = processor_->getLatencySamples();
    context_.sampleRate = rate;
    context_.timeSigNumerator = 4;
    context_.timeSigDenominator = 4;
    return true;
}

bool Processor::setup_buses(double rate, std::string& error) {
    if (processor_->canProcessSampleSize(kSample32) != kResultTrue) {
        error = "plugin has no 32-bit float processing";
        return false;
    }
    const int32 ins = component_->getBusCount(kAudio, kInput);
    const int32 outs = component_->getBusCount(kAudio, kOutput);
    std::vector<SpeakerArrangement> in_arr(static_cast<std::size_t>(ins), SpeakerArr::kEmpty);
    std::vector<SpeakerArrangement> out_arr(static_cast<std::size_t>(outs), SpeakerArr::kEmpty);
    for (int32 i = 0; i < ins; ++i) {
        processor_->getBusArrangement(kInput, i, in_arr[static_cast<std::size_t>(i)]);
    }
    for (int32 i = 0; i < outs; ++i) {
        processor_->getBusArrangement(kOutput, i, out_arr[static_cast<std::size_t>(i)]);
    }
    // Main buses: the first bus of type kMain in each direction, asked for stereo.
    auto main_bus = [&](BusDirection dir, int32 count) {
        for (int32 i = 0; i < count; ++i) {
            BusInfo info{};
            if (component_->getBusInfo(kAudio, dir, i, info) == kResultOk && info.busType == kMain) {
                return static_cast<int>(i);
            }
        }
        return count > 0 ? 0 : -1;
    };
    main_in_ = main_bus(kInput, ins);
    main_out_ = main_bus(kOutput, outs);
    if (main_in_ >= 0) {
        in_arr[static_cast<std::size_t>(main_in_)] = SpeakerArr::kStereo;
    }
    if (main_out_ >= 0) {
        out_arr[static_cast<std::size_t>(main_out_)] = SpeakerArr::kStereo;
    }
    if (processor_->setBusArrangements(in_arr.data(), ins, out_arr.data(), outs) != kResultTrue) {
        // The plugin keeps its own arrangement (mono effects, for instance): read it back.
        for (int32 i = 0; i < ins; ++i) {
            processor_->getBusArrangement(kInput, i, in_arr[static_cast<std::size_t>(i)]);
        }
        for (int32 i = 0; i < outs; ++i) {
            processor_->getBusArrangement(kOutput, i, out_arr[static_cast<std::size_t>(i)]);
        }
    }
    for (int32 i = 0; i < ins; ++i) {
        component_->activateBus(kAudio, kInput, i, i == main_in_);
    }
    for (int32 i = 0; i < outs; ++i) {
        component_->activateBus(kAudio, kOutput, i, i == main_out_);
    }
    has_events_ = component_->getBusCount(kEvent, kInput) > 0;
    if (has_events_) {
        component_->activateBus(kEvent, kInput, 0, true);
    }

    // Buffers for every bus (the plugin may touch inactive ones too), sized once.
    auto make = [](std::vector<Bus>& buses, std::vector<AudioBusBuffers>& buffers,
                   const std::vector<SpeakerArrangement>& arr) {
        buses.resize(arr.size());
        buffers.assign(arr.size(), AudioBusBuffers{});
        for (std::size_t i = 0; i < arr.size(); ++i) {
            buses[i].resize(SpeakerArr::getChannelCount(arr[i]));
            buffers[i].numChannels = static_cast<int32>(buses[i].channels.size());
            buffers[i].silenceFlags = 0;
            buffers[i].channelBuffers32 = buses[i].pointers.data();
        }
    };
    make(in_buses_, in_buffers_, in_arr);
    make(out_buses_, out_buffers_, out_arr);

    ProcessSetup setup{kRealtime, kSample32, static_cast<int32>(engine::kPluginMaxBlock), rate};
    if (processor_->setupProcessing(setup) != kResultOk) {
        error = "plugin refuses the process setup";
        return false;
    }
    return true;
}

// Restores a "PHV3" blob, or (empty state) hands the component's default state to the controller,
// as the spec asks a host to do after loading.

void Processor::process(const float* const* in, float* const* out, std::uint32_t frames,
                        std::span<const engine::PluginEvent> events, std::span<const engine::PluginParam> params,
                        const engine::PluginTransport& transport) noexcept {
    const auto n = static_cast<int32>(frames);
    in_params_.clear();
    out_params_.clear();
    events_.clear();
    for (const auto& p : params) {
        in_params_.add(p.id, static_cast<int32>(p.offset), p.value);
    }
    for (const auto& e : events) {
        midi_event(e);
    }
    for (std::size_t b = 0; b < in_buses_.size(); ++b) {
        auto& bus = in_buses_[b];
        in_buffers_[b].silenceFlags = 0;
        for (std::size_t c = 0; c < bus.channels.size(); ++c) {
            float* dst = bus.channels[c].data();
            if (static_cast<int>(b) != main_in_ || !in) {
                std::fill_n(dst, frames, 0.0f);
            } else if (bus.channels.size() == 1) {
                for (std::uint32_t i = 0; i < frames; ++i) {
                    dst[i] = 0.5f * (in[0][i] + in[1][i]);
                }
            } else if (c < 2) {
                std::copy_n(in[c], frames, dst);
            } else {
                std::fill_n(dst, frames, 0.0f);
            }
        }
    }
    for (auto& b : out_buffers_) {
        b.silenceFlags = 0;
    }

    context_.state = ProcessContext::kTempoValid | ProcessContext::kContTimeValid |
                     (transport.playing ? ProcessContext::kPlaying : 0);
    context_.tempo = transport.bpm;
    context_.sampleRate = transport.sample_rate;
    if (transport.position_valid) {
        context_.state |=
            ProcessContext::kProjectTimeMusicValid | ProcessContext::kBarPositionValid | ProcessContext::kTimeSigValid;
        context_.projectTimeMusic = transport.ppq;
        context_.barPositionMusic = transport.bar_ppq;
        context_.timeSigNumerator = transport.sig_num;
        context_.timeSigDenominator = transport.sig_den;
        // The same position in samples, at the current tempo.
        context_.projectTimeSamples = static_cast<int64>(transport.ppq * 60.0 / transport.bpm * transport.sample_rate);
    }

    ProcessData data;
    data.processMode = kRealtime;
    data.symbolicSampleSize = kSample32;
    data.numSamples = n;
    data.numInputs = static_cast<int32>(in_buffers_.size());
    data.numOutputs = static_cast<int32>(out_buffers_.size());
    data.inputs = in_buffers_.empty() ? nullptr : in_buffers_.data();
    data.outputs = out_buffers_.empty() ? nullptr : out_buffers_.data();
    data.inputParameterChanges = &in_params_;
    data.outputParameterChanges = &out_params_;
    data.inputEvents = has_events_ ? &events_ : nullptr;
    data.processContext = &context_;
    const bool ok = processor_->process(data) == kResultOk;
    for (auto* changes :
         {static_cast<IParameterChanges*>(&in_params_), static_cast<IParameterChanges*>(&out_params_)}) {
        for (int32 i = 0; i < changes->getParameterCount(); ++i) {
            IParamValueQueue* q = changes->getParameterData(i);
            int32 offset = 0;
            ParamValue value = 0.0;
            if (q && q->getPointCount() > 0 && q->getPoint(q->getPointCount() - 1, offset, value) == kResultTrue) {
                ui_updates_.push(engine::PluginParam{q->getParameterId(), 0, value}); // dropped when full
            }
        }
    }
    context_.continousTimeSamples += n; // (sic: the SDK's spelling)

    if (!ok || main_out_ < 0 || out_buses_[static_cast<std::size_t>(main_out_)].channels.empty()) {
        std::fill_n(out[0], frames, 0.0f);
        std::fill_n(out[1], frames, 0.0f);
        return;
    }
    const auto& bus = out_buses_[static_cast<std::size_t>(main_out_)];
    std::copy_n(bus.channels[0].data(), frames, out[0]);
    std::copy_n(bus.channels[std::min<std::size_t>(1, bus.channels.size() - 1)].data(), frames, out[1]);
}

void Processor::shutdown() {
    if (active_) {
        processor_->setProcessing(false);
        component_->setActive(false);
        active_ = false;
    }
    if (component_cp_ && controller_cp_) {
        component_cp_->disconnect(controller_cp_);
        controller_cp_->disconnect(component_cp_);
    }
    component_cp_ = nullptr;
    controller_cp_ = nullptr;
    if (controller_) {
        controller_->setComponentHandler(nullptr);
        if (!single_) {
            controller_->terminate();
        }
        controller_ = nullptr;
    }
    processor_ = nullptr;
    if (component_ && initialized_) {
        component_->terminate();
    }
    component_ = nullptr;
}

} // namespace detail

std::unique_ptr<engine::PluginProcessor> create(const std::string& path, const std::string& class_id,
                                                double sample_rate, std::span<const std::uint8_t> state,
                                                std::string& error) {
    const auto cid = VST3::UID::fromString(class_id);
    if (!cid) {
        error = "bad class id " + class_id;
        return nullptr;
    }
    auto module = load_module(path, error);
    if (!module) {
        return nullptr;
    }
    auto processor = std::make_unique<detail::Processor>(std::move(module));
    if (!processor->init(*cid, sample_rate, state, error)) {
        return nullptr;
    }
    return processor;
}

} // namespace phos::plugins::vst3
