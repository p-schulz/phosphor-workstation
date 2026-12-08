#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "dsp/modal.h"
#include "engine/voice_chain.h"

namespace phos::engine {

// One EPIANO note (PLAN.md §7.3). TINE and REED: a raised-cosine hammer pulse excites a bank of
// decaying modes (the clamped-free bar's modes), the pickup turns the displacement into voltage, and a
// note-off moves every mode to the damper's decay and adds a short thump. FM: one carrier and one
// modulator whose index decays faster than the carrier. Then the shared VoiceChain (filter, level,
// pan). No allocation; the mode coefficients are computed at note-on and when the pitch bends.
class EpianoVoice {
public:
    static constexpr int kModes = 4;

    void start(const model::SamplerParams& p, const model::EpianoParams& e, int note, float velocity, float rate,
               std::uint32_t seed) noexcept;
    void release() noexcept;
    void kill() noexcept { chain_.kill(); }
    bool active() const noexcept { return chain_.active() && !silent_; }
    bool releasing() const noexcept { return damped_; }
    float level() const noexcept { return chain_.level() * std::min(1.0f, level_); }
    int note() const noexcept { return note_; }

    void render(float* left, float* right, std::size_t frames, const model::SamplerParams& p,
                const model::EpianoParams& e, double pitch) noexcept;

    // Clamped-free (cantilever) bar, Euler–Bernoulli: mode frequencies relative to the first
    // (roots of cos·cosh = −1: 1.8751², 4.6941², 7.8548², 10.9955², divided by 1.8751²).
    static constexpr std::array<double, kModes> kBarRatios = {1.0, 6.2669, 17.5475, 34.3861};
    // Hammer contact time in ms for a velocity 0..1, hardness 0..1 and MIDI note.
    static double contact_ms(float velocity, float hardness, int note) noexcept;
    // T60 of the fundamental in seconds.
    static double base_t60_s(model::EpianoModel m, int note, float decay) noexcept;

private:
    void tune(double pitch) noexcept;
    float sample_bar(model::EpianoModel m) noexcept;
    float sample_fm(const model::EpianoParams& e) noexcept;

    VoiceChain chain_;
    model::EpianoModel model_ = model::EpianoModel::Tine;
    std::array<dsp::ModalResonator, kModes> modes_{};
    std::array<double, kModes> gain_{};     // input gain per mode (amplitude of its ringing per unit pulse)
    std::array<double, kModes> t60_{};      // ringing T60 per mode, seconds
    std::array<double, kModes> r_target_{}; // damper: radius each mode moves to
    int modes_on_ = kModes;                 // modes below 0.45 fs
    float rate_ = 48000.0f;
    int note_ = 60;
    double f0_ = 261.6;
    double pitch_ = 1.0;
    // Hammer
    int pulse_len_ = 1;
    int pulse_pos_ = 0;
    double pulse_amp_ = 0.0;
    // Pickup
    double u0_ = 0.5;
    double swing_ = 0.5;
    double out_norm_ = 1.0;
    double reed_a_ = 0.3;
    double prev_flux_ = 0.0;
    double lp_ = 0.0; // pickup coil / preamp low-pass state
    double lp_coef_ = 0.5;
    double dc_x_ = 0.0; // DC blocker (REED)
    double dc_y_ = 0.0;
    // FM
    double ph_c_ = 0.0;
    double ph_m_ = 0.0;
    double env_c_ = 0.0;
    double env_i_ = 0.0;
    double dec_c_ = 1.0; // per-sample multipliers
    double dec_i_ = 1.0;
    double dec_c_target_ = 1.0;
    double index_ = 0.0;
    double index_floor_ = 0.0;
    // Damper and thump
    bool damped_ = false;
    double damp_step_ = 0.1;
    float thump_ = 0.0f;
    float thump_dec_ = 0.999f;
    float thump_lp_ = 0.0f;
    std::uint32_t noise_ = 1;
    // Lifetime
    float level_ = 1.0f;
    float hold_ = 0.99f; // per chunk
    std::uint32_t age_ = 0;
    // Position in the current 16-frame chunk and its peak: the chunk grid runs from the note's start,
    // not from each render call, so the sound does not depend on the block size (offline = live).
    std::uint32_t chunk_pos_ = 0;
    float chunk_peak_ = 0.0f;
    bool silent_ = false;
};

} // namespace phos::engine
