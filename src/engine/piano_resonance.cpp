#include "engine/piano_resonance.h"

#include <algorithm>
#include <cmath>

namespace phos::engine {

namespace {

constexpr double kMaxRate = 192000.0;
constexpr float kOutput = 0.5f; // RESONANCE 1: the stage at half the level its strings reach

int capacity_of(int note) {
    // ET pitch, minus 1 % for the stretch of the low bass, plus room for the Thiran's last sample.
    const double hz = 440.0 * std::exp2((note - 69) / 12.0);
    return static_cast<int>(std::ceil(kMaxRate / hz * 1.01)) + 4;
}

} // namespace

std::size_t PianoResonance::memory_frames() noexcept {
    std::size_t total = 0;
    for (int k = 0; k < kStrings; ++k) {
        total += static_cast<std::size_t>(capacity_of(dsp::piano::kLowKey + k));
    }
    return total;
}

void PianoResonance::attach(float* memory) noexcept {
    for (int k = 0; k < kStrings; ++k) {
        String& s = strings_[static_cast<std::size_t>(k)];
        s.line = memory;
        s.capacity = capacity_of(dsp::piano::kLowKey + k);
        memory += s.capacity;
        // The player's view: bass to the left, treble to the right, within ±0.4.
        const float pan = 0.4f * (static_cast<float>(k) / (kStrings - 1) * 2.0f - 1.0f);
        s.pan_l = 1.0f - pan;
        s.pan_r = 1.0f + pan;
    }
}

void PianoResonance::prepare(float rate) noexcept {
    rate_ = rate;
    dc_coef_ = std::exp(-2.0f * 3.14159265f * 20.0f / rate);
}

void PianoResonance::bind(int slot, int bus) noexcept {
    in_dc_ = {};
    out_dc_ = {};
    slot_ = slot;
    bus_ = bus;
    level_ = 0.0f;
    for (String& s : strings_) {
        s.pos = 0;
        s.y1 = s.th_x1 = s.th_y1 = 0.0;
        s.damp = 1.0;
        s.quiet = 0;
    }
    fresh_ = true;
}

void PianoResonance::render(const float* in, float* left, float* right, std::size_t n, const PianoTables& tables,
                            float amount, bool pedal, const std::array<std::uint64_t, 2>& sounding) noexcept {
    const double damp_step = 1.0 - std::exp(-static_cast<double>(n) / (0.02 * rate_));
    const float out_gain = kOutput * std::clamp(amount, 0.0f, 1.0f);
    float peak = 0.0f;
    std::array<float, 64> sum_l{};
    std::array<float, 64> sum_r{};
    std::array<float, 64> x{};
    n = std::min<std::size_t>(n, sum_l.size());
    for (std::size_t i = 0; i < n; ++i) {
        x[i] = in[i] - in_dc_[0] + dc_coef_ * in_dc_[1];
        in_dc_[0] = in[i];
        in_dc_[1] = x[i];
    }
    for (int k = 0; k < kStrings; ++k) {
        const int note = dsp::piano::kLowKey + k;
        const PianoKey& key = tables.keys[static_cast<std::size_t>(note)];
        const auto& c = key.sympathetic;
        String& s = strings_[static_cast<std::size_t>(k)];
        const bool open = pedal || !key.damper;
        s.damp += ((open ? 0.0 : 1.0) - s.damp) * damp_step;
        const int length = std::clamp(c.delay, 1, s.capacity);
        if (fresh_) {
            std::fill_n(s.line, length, 0.0f);
        }
        if (s.damp > 0.999 && s.quiet >= length) {
            continue; // damped and silent: nothing to do
        }
        if (s.pos >= length) {
            s.pos = 0;
        }
        const double a1 = c.loss.a1 + (c.damper.a1 - c.loss.a1) * s.damp;
        const double b0 =
            c.loss.g * (1.0 + c.loss.a1) + (c.damper.g * (1.0 + c.damper.a1) - c.loss.g * (1.0 + c.loss.a1)) * s.damp;
        const bool driven = open && (sounding[static_cast<std::size_t>(note >> 6)] >> (note & 63) & 1u) == 0;
        const double gain = driven ? c.gain : 0.0;
        float* line = s.line;
        for (std::size_t i = 0; i < n; ++i) {
            const double out = line[s.pos];
            const double y = b0 * out - a1 * s.y1;
            s.y1 = y;
            const double th = c.thiran * (y - s.th_y1) + s.th_x1;
            s.th_x1 = y;
            s.th_y1 = th;
            line[s.pos] = static_cast<float>(th + gain * x[i]);
            if (++s.pos >= length) {
                s.pos = 0;
            }
            const auto o = static_cast<float>(out);
            s.quiet = std::fabs(o) < 1e-7f ? s.quiet + 1 : 0;
            sum_l[i] += o * s.pan_l;
            sum_r[i] += o * s.pan_r;
        }
    }
    fresh_ = false;
    for (std::size_t i = 0; i < n; ++i) {
        const float l = sum_l[i] - out_dc_[0] + dc_coef_ * out_dc_[1];
        out_dc_[0] = sum_l[i];
        out_dc_[1] = l;
        const float r = sum_r[i] - out_dc_[2] + dc_coef_ * out_dc_[3];
        out_dc_[2] = sum_r[i];
        out_dc_[3] = r;
        left[i] += l * out_gain;
        right[i] += r * out_gain;
        peak = std::max(peak, std::max(std::fabs(l), std::fabs(r)));
    }
    level_ = std::max(peak, level_ * std::exp(-static_cast<float>(n) / (0.1f * rate_)));
}

} // namespace phos::engine
