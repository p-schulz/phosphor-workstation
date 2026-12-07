#include "engine/piano_voice.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace phos::engine {

namespace {

constexpr double kTwoPi = 2.0 * std::numbers::pi;
constexpr std::size_t kChunk = 16;         // damper ramp and level tracking step, frames
constexpr double kStrikePoint = 1.0 / 8.0; // hammer at 1/8 of the speaking length: every 8th partial is weak

} // namespace

double PianoVoice::contact_ms(float velocity, float hardness, int note) noexcept {
    const double v = std::clamp(velocity, 0.0f, 1.0f);
    const double h = std::clamp(hardness, 0.0f, 1.0f);
    const double ms = 4.0 * std::exp2(-2.0 * (0.6 * v + 0.4 * h)) * std::exp2(-(note - 21) / 40.0);
    return std::clamp(ms, 0.3, 6.0);
}

void PianoVoice::start(const model::SamplerParams& p, const model::PianoParams& pp, const PianoKey& key, int note,
                       float velocity, float rate) noexcept {
    chain_.start(p, note, velocity, rate);
    rate_ = rate;
    note_ = note;
    age_ = 0;
    level_ = 1.0f;
    damped_ = false;
    has_damper_ = key.damper;
    silent_ = key.loops == 0 || memory_ == nullptr;
    loop_count_ = silent_ ? 0 : key.loops;
    for (int i = 0; i < loop_count_; ++i) {
        const auto& c = key.s[static_cast<std::size_t>(i)];
        Loop& l = loops_[static_cast<std::size_t>(i)];
        l.line = memory_ + static_cast<std::size_t>(i) * kLineFrames;
        l.length = std::clamp(c.delay, 1, kLineFrames);
        l.pos = 0;
        std::fill_n(l.line, l.length, 0.0f);
        l.thiran = c.thiran;
        l.th_x1 = l.th_y1 = 0.0;
        l.stages = std::clamp(c.stages, 0, dsp::piano::kMaxStages);
        l.a = c.a;
        l.ap_x1.fill(0.0);
        l.ap_y1.fill(0.0);
        l.b0 = c.loss.g * (1.0 + c.loss.a1);
        l.a1 = c.loss.a1;
        l.y1 = 0.0;
        l.b0_damp = c.damper.g * (1.0 + c.damper.a1);
        l.a1_damp = c.damper.a1;
        // A pulse of area A entering the loop once per period P gives a fundamental of about 2A/P;
        // 0.25 leaves headroom for the narrow pulse's crest (peaks near 1 at velocity 0.8).
        l.gain = c.gain * key.period * 0.5 * 0.25;
    }
    const double v = std::clamp(velocity, 0.0f, 1.0f);
    pulse_amp_ = std::pow(0.05 + 0.95 * v, 1.7);
    pulse_len_ = std::max(1, static_cast<int>(std::lround(contact_ms(velocity, pp.hardness, note) * 0.001 * rate)));
    strike_delay_ = std::max(1, static_cast<int>(std::lround(key.period * kStrikePoint * 2.0)));
    damp_step_ = 1.0 - std::exp(-static_cast<double>(kChunk) / (0.02 * rate)); // 20 ms crossfade
    hold_ = static_cast<float>(std::exp(-static_cast<double>(kChunk) / (0.05 * rate)));
}

void PianoVoice::release() noexcept {
    if (damped_ || !has_damper_) {
        return; // undamped treble keys ring until they fade
    }
    damped_ = true;
    chain_.release();
}

double PianoVoice::excitation(int n) const noexcept {
    // Raised-cosine force pulse of area pulse_amp_; the wave also leaves the hammer towards the
    // near end and comes back inverted 2·β·P later (β = strike point): a comb 1 − z^-D.
    auto pulse = [&](int i) {
        if (i < 0 || i >= pulse_len_) {
            return 0.0;
        }
        return pulse_amp_ * (1.0 - std::cos(kTwoPi * (i + 0.5) / pulse_len_)) / pulse_len_;
    };
    return pulse(n) - pulse(n - strike_delay_);
}

double PianoVoice::step(Loop& l, double in) noexcept {
    const double out = l.line[l.pos];
    // Loss filter, then the dispersion allpasses, then the Thiran fractional delay.
    double y = l.b0 * out - l.a1 * l.y1;
    l.y1 = y;
    for (int k = 0; k < l.stages; ++k) {
        const auto kk = static_cast<std::size_t>(k);
        const double ap = l.a * (y - l.ap_y1[kk]) + l.ap_x1[kk];
        l.ap_x1[kk] = y;
        l.ap_y1[kk] = ap;
        y = ap;
    }
    const double th = l.thiran * (y - l.th_y1) + l.th_x1;
    l.th_x1 = y;
    l.th_y1 = th;
    l.line[l.pos] = static_cast<float>(th + in * l.gain);
    if (++l.pos >= l.length) {
        l.pos = 0;
    }
    return out;
}

void PianoVoice::render(float* left, float* right, std::size_t frames, const model::SamplerParams& p) noexcept {
    if (silent_) {
        return;
    }
    chain_.chunk(p);
    const int excite_until = pulse_len_ + strike_delay_;
    std::size_t i = 0;
    while (i < frames) {
        const std::size_t n = std::min(kChunk, frames - i);
        if (damped_) {
            for (int k = 0; k < loop_count_; ++k) {
                Loop& l = loops_[static_cast<std::size_t>(k)];
                l.b0 += (l.b0_damp - l.b0) * damp_step_;
                l.a1 += (l.a1_damp - l.a1) * damp_step_;
            }
        }
        float peak = 0.0f;
        for (std::size_t j = 0; j < n; ++j) {
            const double in = age_ < excite_until ? excitation(age_) : 0.0;
            ++age_;
            double y = 0.0;
            for (int k = 0; k < loop_count_; ++k) {
                y += step(loops_[static_cast<std::size_t>(k)], in);
            }
            const auto s = static_cast<float>(y);
            peak = std::max(peak, std::fabs(s));
            chain_.process(s, s, 1.0f, left[i + j], right[i + j]);
        }
        // Peak hold falling with a 50 ms time constant: a bass string's pulse leaves silent gaps
        // between its passes, which must not end the note.
        level_ = std::max(peak, level_ * hold_);
        i += n;
    }
    // Done when the damper has silenced it, or it has rung out (-90 dB) on its own.
    if (age_ > static_cast<int>(0.05f * rate_) && level_ < (damped_ ? 1e-4f : 3e-5f)) {
        silent_ = true;
    }
}

} // namespace phos::engine
