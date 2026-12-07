#include "engine/plugin.h"

#include <algorithm>

#include "core/rt_guard.h"

namespace phos::engine {

PluginInstance::PluginInstance(model::PluginRef ref, std::unique_ptr<PluginProcessor> processor)
    : ref_(std::move(ref)), processor_(std::move(processor)) {}

bool PluginInstance::post_param(std::uint32_t id, double value) {
    return params_.push(PluginParam{id, 0, std::clamp(value, 0.0, 1.0)});
}

bool PluginInstance::set_param(std::uint32_t id, double value) {
    if (!processor_) {
        return false;
    }
    value = std::clamp(value, 0.0, 1.0);
    processor_->set_param_value(id, value);
    return post_param(id, value);
}

void PluginInstance::add_event(const PluginEvent& e) noexcept {
    if (event_count_ < events_.size()) {
        events_[event_count_++] = e;
    }
}

void PluginInstance::process(const float* const* in, float* const* out, std::uint32_t frames,
                             const PluginTransport& transport) noexcept {
    std::size_t params = 0;
    while (params < param_block_.size() && params_.pop(param_block_[params])) {
        ++params;
    }
    if (!processor_ || frames > kPluginMaxBlock) { // placeholder: silent instrument, transparent effect
        for (int c = 0; c < 2; ++c) {
            if (in) {
                std::copy_n(in[c], frames, out[c]);
            } else {
                std::fill_n(out[c], frames, 0.0f);
            }
        }
        event_count_ = 0;
        return;
    }
    {
        rt::ForeignScope foreign(allocations_); // ADR 0002: the plugin's own allocations are counted
        processor_->process(in, out, frames, std::span<const PluginEvent>(events_.data(), event_count_),
                            std::span<const PluginParam>(param_block_.data(), params), transport);
    }
    event_count_ = 0;
}

PluginFx::PluginFx(std::shared_ptr<PluginInstance> instance, float sample_rate)
    : dsp::FxUnit(model::FxType::Plugin, sample_rate), instance_(std::move(instance)), in_l_(kPluginMaxBlock),
      in_r_(kPluginMaxBlock) {}

void PluginFx::process(float* l, float* r, std::size_t frames, const dsp::FxContext& ctx) noexcept {
    const auto n = static_cast<std::uint32_t>(std::min<std::size_t>(frames, kPluginMaxBlock));
    std::copy_n(l, n, in_l_.data());
    std::copy_n(r, n, in_r_.data());
    const float* in[2] = {in_l_.data(), in_r_.data()};
    float* out[2] = {l, r};
    instance_->process(in, out, n, PluginTransport{sample_rate(), ctx.bpm, false});
}

} // namespace phos::engine
