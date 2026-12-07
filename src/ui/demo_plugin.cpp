#include "ui/demo_plugin.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string_view>

namespace phos::ui {

namespace {

struct DemoParam {
    std::string_view name;
    std::string_view units; // "HZ", "MS", "%", "ST"; empty: a list (labels) or plain number
    int steps;              // 0 = continuous
    double value;
    double lo, hi; // plain range for the text
    std::array<std::string_view, 4> labels;
};

// clang-format off
constexpr std::array<DemoParam, 20> kSynth = {{
    {"OSC 1 WAVE", "", 3, 0.0, 0, 3, {"SAW", "SQUARE", "TRIANGLE", "SINE"}},
    {"OSC 1 TUNE", "ST", 48, 0.5, -24, 24, {}},
    {"OSC 2 WAVE", "", 3, 1.0 / 3.0, 0, 3, {"SAW", "SQUARE", "TRIANGLE", "SINE"}},
    {"OSC 2 DETUNE", "CT", 0, 0.56, -50, 50, {}},
    {"OSC MIX", "%", 0, 0.35, 0, 100, {}},
    {"CUTOFF", "HZ", 0, 0.62, 20, 20000, {}},
    {"RESONANCE", "%", 0, 0.28, 0, 100, {}},
    {"ENV AMOUNT", "%", 0, 0.7, -100, 100, {}},
    {"ATTACK", "MS", 0, 0.08, 0, 5000, {}},
    {"DECAY", "MS", 0, 0.3, 0, 5000, {}},
    {"SUSTAIN", "%", 0, 0.65, 0, 100, {}},
    {"RELEASE", "MS", 0, 0.22, 0, 5000, {}},
    {"LFO RATE", "HZ", 0, 0.4, 0, 20, {}},
    {"LFO DEPTH", "%", 0, 0.15, 0, 100, {}},
    {"GLIDE", "MS", 0, 0.0, 0, 1000, {}},
    {"VOLUME", "%", 0, 0.8, 0, 100, {}},
    {"CHORUS", "%", 0, 0.25, 0, 100, {}},
    {"DELAY TIME", "MS", 0, 0.375, 0, 2000, {}},
    {"DELAY FDBK", "%", 0, 0.3, 0, 100, {}},
    {"PROGRAM", "", 7, 0.0, 0, 7, {}},
}};
constexpr std::array<DemoParam, 4> kDelay = {{
    {"TIME", "MS", 0, 0.375, 0, 2000, {}},
    {"FEEDBACK", "%", 0, 0.4, 0, 100, {}},
    {"SYNC", "", 1, 1.0, 0, 1, {"OFF", "ON"}},
    {"MIX", "%", 0, 0.3, 0, 100, {}},
}};
// clang-format on

class DemoPlugin final : public engine::PluginProcessor {
public:
    explicit DemoPlugin(std::span<const DemoParam> params) : table_(params) {
        for (std::size_t i = 0; i < params.size(); ++i) {
            engine::PluginParamInfo p;
            p.id = static_cast<std::uint32_t>(100 + i); // ids are the plugin's, not indices
            p.name = std::string(params[i].name);
            p.units = std::string(params[i].units);
            p.steps = params[i].steps;
            p.default_value = params[i].value;
            p.program = params[i].name == "PROGRAM";
            info_.push_back(std::move(p));
            values_.push_back(params[i].value);
        }
    }
    void process(const float* const*, float* const* out, std::uint32_t frames, std::span<const engine::PluginEvent>,
                 std::span<const engine::PluginParam>, const engine::PluginTransport&) noexcept override {
        std::fill_n(out[0], frames, 0.0f);
        std::fill_n(out[1], frames, 0.0f);
    }
    const std::vector<engine::PluginParamInfo>& params() const override { return info_; }
    double param_value(std::uint32_t id) const override {
        const auto i = index(id);
        return i < values_.size() ? values_[i] : 0.0;
    }
    std::string param_text(std::uint32_t id, double v) const override {
        const auto i = index(id);
        if (i >= table_.size()) {
            return {};
        }
        const DemoParam& p = table_[i];
        if (p.steps > 0) {
            const auto k = static_cast<std::size_t>(std::lround(v * p.steps));
            if (k < p.labels.size() && !p.labels[k].empty()) {
                return std::string(p.labels[k]);
            }
            return std::to_string(k + 1);
        }
        // Frequencies on a log scale, times on a cubic one, the rest linear.
        double plain = p.lo + v * (p.hi - p.lo);
        if (p.units == "HZ" && p.lo > 0) {
            plain = p.lo * std::pow(p.hi / p.lo, v);
        } else if (p.units == "MS") {
            plain = p.hi * v * v * v;
        }
        char buf[32];
        std::snprintf(buf, sizeof buf, plain < 10 && p.units != "%" ? "%.2f %s" : "%.0f %s", plain,
                      std::string(p.units).c_str());
        return buf;
    }
    void set_param_value(std::uint32_t id, double v) override {
        if (const auto i = index(id); i < values_.size()) {
            values_[i] = v;
        }
    }

private:
    std::size_t index(std::uint32_t id) const { return id >= 100 ? id - 100 : values_.size(); }
    std::span<const DemoParam> table_;
    std::vector<engine::PluginParamInfo> info_;
    std::vector<double> values_;
};

} // namespace

const std::vector<engine::PluginChoice>& demo_plugin_catalog() {
    static const std::vector<engine::PluginChoice> catalog = {
        {"DEMO", "DEMO-PIANO", "DEMO PIANO", "PHOSPHOR", "1.0", "Instrument|Piano", true},
        {"DEMO", "DEMO-SYNTH", "DEMO SYNTH", "PHOSPHOR", "1.0", "Instrument|Synth", true},
        {"DEMO", "DEMO-DELAY", "DEMO DELAY", "PHOSPHOR", "1.0", "Fx|Delay", false},
        {"DEMO", "DEMO-EQ", "DEMO EQ", "PHOSPHOR", "1.0", "Fx|EQ", false},
        {"DEMO", "DEMO-REVERB", "DEMO REVERB", "PHOSPHOR", "1.0", "Fx|Reverb", false},
    };
    return catalog;
}

std::unique_ptr<engine::PluginProcessor> make_demo_plugin(const std::string& name) {
    if (name == "DEMO DELAY" || name == "DEMO EQ" || name == "DEMO REVERB") {
        return std::make_unique<DemoPlugin>(kDelay);
    }
    return std::make_unique<DemoPlugin>(kSynth);
}

} // namespace phos::ui
