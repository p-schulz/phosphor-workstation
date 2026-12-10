#include "engine/epiano_voice.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace phos::engine {

namespace {

constexpr double kTwoPi = 2.0 * std::numbers::pi;
constexpr std::size_t kChunk = 16; // damper ramp and level tracking step, frames

// Mode levels and decays relative to the fundamental. The tine's upper modes are quiet, but the
// magnetic pickup differentiates (×ratio), so they still ping; the reed's pickup does not.
constexpr std::array<double, EpianoVoice::kModes> kTineAmp = {1.0, 0.06, 0.015, 0.004};
constexpr std::array<double, EpianoVoice::kModes> kTineT60 = {1.0, 0.05, 0.02, 0.01};
constexpr std::array<double, EpianoVoice::kModes> kReedAmp = {1.0, 0.12, 0.03, 0.01};
constexpr std::array<double, EpianoVoice::kModes> kReedT60 = {1.0, 0.12, 0.05, 0.02};

double note_hz(int note) { return 440.0 * std::exp2((note - 69) / 12.0); }

} // namespace

double EpianoVoice::contact_ms(float velocity, float hardness, int note) noexcept {
    const double v = std::clamp(velocity, 0.0f, 1.0f);
    const double h = std::clamp(hardness, 0.0f, 1.0f);
    // Harder hits and harder hammers compress the felt faster; treble hammers are smaller.
    const double ms = 3.0 * std::exp2(-2.5 * (0.6 * v + 0.4 * h)) * std::exp2(-(note - 60) / 48.0);
    return std::clamp(ms, 0.25, 5.0);
}

double EpianoVoice::base_t60_s(model::EpianoModel m, int note, float decay) noexcept {
    const double t =
        m == model::EpianoModel::Reed ? 5.0 * std::exp2(-(note - 36) / 18.0) : 9.0 * std::exp2(-(note - 36) / 20.0);
    return std::clamp(t * static_cast<double>(decay), 0.1, 30.0);
}

void EpianoVoice::start(const model::SamplerParams& p, const model::EpianoParams& e, int note, float velocity,
                        float rate, std::uint32_t seed) noexcept {
    chain_.start(p, note, velocity, rate);
    model_ = e.model;
    rate_ = rate;
    note_ = note;
    f0_ = note_hz(note) * std::exp2(static_cast<double>(p.fine_cents) / 1200.0);
    pitch_ = 1.0;
    noise_ = seed | 1u;
    damped_ = false;
    silent_ = false;
    level_ = 1.0f;
    age_ = 0;
    chunk_pos_ = 0;
    chunk_peak_ = 0.0f;
    thump_ = 0.0f;
    thump_lp_ = 0.0f;
    prev_flux_ = 0.0;
    lp_ = 0.0;
    dc_x_ = 0.0;
    dc_y_ = 0.0;

    const double v = std::clamp(velocity, 0.0f, 1.0f);
    // Displacement grows faster than linearly with key velocity: soft notes stay soft.
    const double amp = std::pow(0.08 + 0.92 * v, 1.6);
    const double t60 = base_t60_s(e.model, note, e.decay);
    damp_step_ = 1.0 - std::exp(-static_cast<double>(kChunk) / (0.005 * rate)); // 5 ms crossfade
    hold_ = static_cast<float>(std::exp(-static_cast<double>(kChunk) / (0.05 * rate)));

    if (e.model == model::EpianoModel::Fm) {
        ph_c_ = 0.0;
        ph_m_ = 0.0;
        env_c_ = amp;
        env_i_ = 1.0;
        dec_c_ = dsp::t60_radius(t60, rate);
        dec_c_target_ = dec_c_;
        dec_i_ = dsp::t60_radius(t60 * 0.06, rate);
        index_ = e.fm_index * (0.25 + 0.75 * v) * (0.6 + 0.8 * e.hardness);
        index_floor_ = 0.0; // the high-ratio "tine" sideband is the attack only
        pulse_len_ = 0;
        pulse_pos_ = 0;
        return;
    }

    const auto& amps = e.model == model::EpianoModel::Reed ? kReedAmp : kTineAmp;
    const auto& t60s = e.model == model::EpianoModel::Reed ? kReedT60 : kTineT60;
    for (int k = 0; k < kModes; ++k) {
        const auto kk = static_cast<std::size_t>(k);
        gain_[kk] = amps[kk] * (k == 0 ? 1.0 : 2.0 * e.bell);
        t60_[kk] = std::max(0.004, t60 * t60s[kk]);
        modes_[kk].reset();
        modes_[kk].set(f0_ * kBarRatios[kk], dsp::t60_radius(t60_[kk], rate), rate);
        r_target_[kk] = modes_[kk].radius();
    }
    tune(1.0);

    pulse_len_ = std::max(1, static_cast<int>(std::lround(contact_ms(velocity, e.hardness, note) * 0.001 * rate)));
    pulse_pos_ = 0;
    pulse_amp_ = amp;

    const double w0 = 2.0 * std::sin(std::numbers::pi * std::min(f0_, 0.45 * rate) / rate); // |1 − e^(−jw)|
    u0_ = 0.8 * e.pickup;
    swing_ = 0.15 + 1.2 * e.drive;
    out_norm_ = 1.0 / (dsp::kTineFluxMaxSlope * swing_ * w0);
    reed_a_ = 0.15 + 0.6 * e.drive;
    prev_flux_ = dsp::tine_flux(u0_); // at rest: no step at the first sample
    lp_coef_ = 1.0 - std::exp(-kTwoPi * 7000.0 / rate);
}

void EpianoVoice::tune(double pitch) noexcept {
    pitch_ = pitch;
    modes_on_ = 0;
    for (int k = 0; k < kModes; ++k) {
        const double hz = f0_ * pitch * kBarRatios[static_cast<std::size_t>(k)];
        if (hz >= 0.45 * rate_) {
            break; // ratios rise: the rest are above too
        }
        modes_[static_cast<std::size_t>(k)].set_frequency(hz, rate_);
        modes_on_ = k + 1;
    }
}

void EpianoVoice::release() noexcept {
    if (damped_) {
        return;
    }
    damped_ = true;
    chain_.release(); // the damper itself is applied in render(), from the live DAMPER value
    // Damper thump: felt landing on the tine, scaled by how loud the note still is.
    thump_ = 0.25f * std::min(1.0f, level_);
    thump_dec_ = std::exp(-1.0f / (0.012f * rate_));
}

float EpianoVoice::sample_bar(model::EpianoModel m) noexcept {
    double x = 0.0;
    if (pulse_pos_ < pulse_len_) {
        const double t = (pulse_pos_ + 0.5) / pulse_len_;
        x = pulse_amp_ * (1.0 - std::cos(kTwoPi * t)) / pulse_len_; // raised cosine, area = pulse_amp_
        ++pulse_pos_;
    }
    double d = 0.0;
    for (int k = 0; k < modes_on_; ++k) {
        d += modes_[static_cast<std::size_t>(k)].process(x * gain_[static_cast<std::size_t>(k)]);
    }
    double y = 0.0;
    if (m == model::EpianoModel::Reed) {
        const double v = dsp::reed_pickup(d, reed_a_);
        // DC blocker (~10 Hz): the asymmetric pickup shifts the mean.
        y = v - dc_x_ + 0.9987 * dc_y_;
        dc_x_ = v;
        dc_y_ = y;
    } else {
        const double flux = dsp::tine_flux(u0_ + swing_ * d);
        y = (prev_flux_ - flux) * out_norm_; // coil voltage: −dφ/dt, positive for a positive swing at u0 > 0
        prev_flux_ = flux;
    }
    lp_ += lp_coef_ * (y - lp_);
    return static_cast<float>(lp_);
}

float EpianoVoice::sample_fm(const model::EpianoParams& e) noexcept {
    const double fc = f0_ * pitch_;
    const double idx = index_ * (index_floor_ + (1.0 - index_floor_) * env_i_);
    const double y = env_c_ * std::sin(kTwoPi * ph_c_ + idx * std::sin(kTwoPi * ph_m_));
    ph_c_ += fc / rate_;
    ph_c_ -= std::floor(ph_c_);
    ph_m_ += fc * static_cast<double>(e.fm_ratio) / rate_;
    ph_m_ -= std::floor(ph_m_);
    env_c_ *= dec_c_;
    env_i_ *= dec_i_;
    return static_cast<float>(y);
}

void EpianoVoice::render(float* left, float* right, std::size_t frames, const model::SamplerParams& p,
                         const model::EpianoParams& e, double pitch) noexcept {
    if (silent_) {
        return;
    }
    chain_.chunk(p);
    if (model_ != model::EpianoModel::Fm && std::fabs(pitch - pitch_) > 1e-9) {
        tune(pitch);
    }
    pitch_ = pitch;
    if (damped_) {
        const double damper_s = 0.001 * static_cast<double>(e.damper_ms);
        if (model_ == model::EpianoModel::Fm) {
            dec_c_target_ = std::min(dec_c_target_, dsp::t60_radius(damper_s, rate_));
        } else {
            for (int k = 0; k < kModes; ++k) {
                const auto kk = static_cast<std::size_t>(k);
                r_target_[kk] = dsp::t60_radius(std::min(t60_[kk], damper_s), rate_);
            }
        }
    }
    const float noise_level = e.noise;
    std::size_t i = 0;
    while (i < frames) {
        const std::size_t n = std::min(kChunk - chunk_pos_, frames - i);
        if (damped_ && chunk_pos_ == 0) {
            if (model_ == model::EpianoModel::Fm) {
                dec_c_ += (dec_c_target_ - dec_c_) * damp_step_;
            } else {
                for (int k = 0; k < modes_on_; ++k) {
                    auto& m = modes_[static_cast<std::size_t>(k)];
                    m.set_radius(m.radius() + (r_target_[static_cast<std::size_t>(k)] - m.radius()) * damp_step_);
                }
            }
        }
        float peak = chunk_peak_;
        for (std::size_t j = 0; j < n; ++j) {
            float y = model_ == model::EpianoModel::Fm ? sample_fm(e) : sample_bar(model_);
            if (thump_ > 1e-6f) {
                noise_ = noise_ * 1664525u + 1013904223u;
                const float w = static_cast<float>(static_cast<std::int32_t>(noise_)) * (1.0f / 2147483648.0f);
                thump_lp_ += 0.04f * (w - thump_lp_); // ~300 Hz at 48 kHz
                y += thump_lp_ * thump_ * noise_level;
                thump_ *= thump_dec_;
            }
            peak = std::max(peak, std::fabs(y));
            chain_.process(y, y, 1.0f, left[i + j], right[i + j]);
        }
        chunk_peak_ = peak;
        chunk_pos_ += static_cast<std::uint32_t>(n);
        if (chunk_pos_ == kChunk) {
            level_ = std::max(peak, level_ * hold_); // peak hold, 50 ms time constant
            chunk_pos_ = 0;
            chunk_peak_ = 0.0f;
        }
        age_ += static_cast<std::uint32_t>(n);
        i += n;
    }
    // Done when the damper has silenced it, or the note has rung out (-90 dB) on its own.
    const bool settled = age_ > static_cast<std::uint32_t>(0.02f * rate_) && pulse_pos_ >= pulse_len_;
    if (settled && thump_ <= 1e-6f && level_ < (damped_ ? 1e-4f : 3e-5f)) {
        silent_ = true;
    }
}

} // namespace phos::engine
