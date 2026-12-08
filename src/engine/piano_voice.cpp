#include "engine/piano_voice.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace phos::engine {

namespace {

constexpr std::size_t kChunk = 16;         // damper ramp and level tracking step, frames
constexpr double kStrikePoint = 1.0 / 8.0; // hammer at 1/8 of the speaking length: every 8th partial is weak

} // namespace

void PianoVoice::start(const model::SamplerParams& p, const model::PianoParams& pp, const PianoTables& tables, int note,
                       float velocity, float rate, std::uint32_t seed) noexcept {
    const PianoKey& key = tables.keys[static_cast<std::size_t>(std::clamp(note, 0, 127))];
    chain_.start(p, note, velocity, rate);
    rate_ = rate;
    note_ = note;
    age_ = 0;
    level_ = 1.0f;
    chunk_pos_ = 0;
    chunk_peak_ = 0.0f;
    damped_ = false;
    has_damper_ = key.damper;
    exc_ = tables.excitation.get();
    silent_ = key.loops == 0 || memory_ == nullptr || exc_ == nullptr || exc_->length == 0;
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
    if (silent_) {
        return;
    }
    excite(pp, key, velocity, seed);
    damp_step_ = 1.0 - std::exp(-static_cast<double>(kChunk) / (0.02 * rate)); // 20 ms crossfade
    hold_ = static_cast<float>(std::exp(-static_cast<double>(kChunk) / (0.05 * rate)));
}

void PianoVoice::restrike(const model::SamplerParams& p, const model::PianoParams& pp, const PianoTables& tables,
                          float velocity, std::uint32_t seed) noexcept {
    const PianoKey& key = tables.keys[static_cast<std::size_t>(std::clamp(note_, 0, 127))];
    bool same = !silent_ && key.loops == loop_count_ && tables.excitation && tables.excitation->length > 0;
    for (int i = 0; same && i < loop_count_; ++i) {
        same = std::clamp(key.s[static_cast<std::size_t>(i)].delay, 1, kLineFrames) ==
               loops_[static_cast<std::size_t>(i)].length;
    }
    if (!same) {
        start(p, pp, tables, note_, velocity, rate_, seed);
        return;
    }
    chain_.restrike(p, velocity);
    exc_ = tables.excitation.get();
    for (int i = 0; i < loop_count_; ++i) { // undamped losses again (the damper may have moved them)
        const auto& c = key.s[static_cast<std::size_t>(i)];
        Loop& l = loops_[static_cast<std::size_t>(i)];
        l.b0 = c.loss.g * (1.0 + c.loss.a1);
        l.a1 = c.loss.a1;
        l.gain = c.gain * key.period * 0.5 * 0.25;
    }
    damped_ = false;
    age_ = 0;
    level_ = std::max(level_, 1.0f);
    excite(pp, key, velocity, seed);
}

void PianoVoice::excite(const model::PianoParams& pp, const PianoKey& key, float velocity,
                        std::uint32_t seed) noexcept {
    const float rate = rate_;
    // Velocity 0..1 spans the layers (0.3 .. 5 m/s, even in log): crossfade the two around it.
    const double pos = std::clamp(static_cast<double>(velocity), 0.0, 1.0) * (PianoExcitation::kLayers - 1);
    const int l0 = std::min(static_cast<int>(pos), PianoExcitation::kLayers - 2);
    w1_ = pos - l0;
    w0_ = 1.0 - w1_;
    layer0_ = exc_->table(key.group, l0);
    layer1_ = exc_->table(key.group, l0 + 1);
    exc_len_ = static_cast<int>(exc_->length);
    strike_delay_ = std::max(1, static_cast<int>(std::lround(key.period * kStrikePoint * 2.0)));
    excite_until_ = exc_len_ + strike_delay_;
    // Key bottoming and hammer shank: a short low thud, louder for hard playing.
    noise_ = seed | 1u;
    thump_ = 0.08f * pp.key_noise * velocity * velocity;
    thump_dec_ = std::exp(-1.0f / (0.015f * rate));
    thump_lp_ = 0.0f;
}

void PianoVoice::release() noexcept {
    if (damped_ || !has_damper_) {
        return; // undamped treble keys ring until they fade
    }
    damped_ = true;
    chain_.release();
}

double PianoVoice::excitation(int n) const noexcept {
    // The wave also leaves the hammer towards the near end and comes back inverted 2·β·P later
    // (β = strike point): a comb 1 − z^-D.
    auto at = [&](int i) {
        if (i < 0 || i >= exc_len_) {
            return 0.0;
        }
        const auto ii = static_cast<std::size_t>(i);
        return w0_ * layer0_[ii] + w1_ * layer1_[ii];
    };
    return at(n) - at(n - strike_delay_);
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
    std::size_t i = 0;
    while (i < frames) {
        const std::size_t n = std::min(kChunk - chunk_pos_, frames - i);
        if (damped_ && chunk_pos_ == 0) {
            for (int k = 0; k < loop_count_; ++k) {
                Loop& l = loops_[static_cast<std::size_t>(k)];
                l.b0 += (l.b0_damp - l.b0) * damp_step_;
                l.a1 += (l.a1_damp - l.a1) * damp_step_;
            }
        }
        float peak = chunk_peak_;
        for (std::size_t j = 0; j < n; ++j) {
            const double in = age_ < excite_until_ ? excitation(age_) : 0.0;
            ++age_;
            double y = 0.0;
            for (int k = 0; k < loop_count_; ++k) {
                y += step(loops_[static_cast<std::size_t>(k)], in);
            }
            auto s = static_cast<float>(y);
            if (thump_ > 1e-6f) {
                noise_ = noise_ * 1664525u + 1013904223u;
                const float w = static_cast<float>(static_cast<std::int32_t>(noise_)) * (1.0f / 2147483648.0f);
                thump_lp_ += 0.02f * (w - thump_lp_); // ~150 Hz at 48 kHz
                s += thump_lp_ * thump_;
                thump_ *= thump_dec_;
            }
            peak = std::max(peak, std::fabs(s));
            chain_.process(s, s, 1.0f, left[i + j], right[i + j]);
        }
        // Peak hold falling with a 50 ms time constant: a bass string's pulse leaves silent gaps
        // between its passes, which must not end the note.
        chunk_peak_ = peak;
        chunk_pos_ += static_cast<std::uint32_t>(n);
        if (chunk_pos_ == kChunk) {
            level_ = std::max(peak, level_ * hold_);
            chunk_pos_ = 0;
            chunk_peak_ = 0.0f;
        }
        i += n;
    }
    // Done when the damper has silenced it, or it has rung out (-90 dB) on its own.
    if (age_ > excite_until_ && thump_ <= 1e-6f && level_ < (damped_ ? 1e-4f : 3e-5f)) {
        silent_ = true;
    }
}

} // namespace phos::engine
