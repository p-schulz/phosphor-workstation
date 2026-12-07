#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "engine/piano_tables.h"
#include "engine/voice_chain.h"

namespace phos::engine {

// One PIANO note (PLAN.md §7.3, M12 K3): 2 or 3 waveguide string loops (delay line → loss filter →
// dispersion allpasses → Thiran allpass), excited by a felt-hammer pulse shaped by the strike
// position, then the shared VoiceChain. The coefficients are copied from the key's PianoTables entry
// at note-on, so a voice holds no pointer into a snapshot. Delay-line memory belongs to the
// VoicePool (attach()), sized at construction for A0 at 192 kHz.
//
// K4 replaces the pulse with the commuted hammer-and-soundboard excitation tables.
class PianoVoice {
public:
    static constexpr int kLineFrames = 8192; // A0 at 192 kHz needs ~6980
    static constexpr std::size_t kMemoryFrames = static_cast<std::size_t>(kLineFrames) * dsp::piano::kMaxLoops;

    void attach(float* memory) noexcept { memory_ = memory; }
    void start(const model::SamplerParams& p, const model::PianoParams& pp, const PianoKey& key, int note,
               float velocity, float rate) noexcept;
    void release() noexcept;
    void kill() noexcept { chain_.kill(); }
    bool active() const noexcept { return chain_.active() && !silent_; }
    bool releasing() const noexcept { return damped_; }
    float level() const noexcept { return chain_.level() * std::min(1.0f, level_); }
    int note() const noexcept { return note_; }

    void render(float* left, float* right, std::size_t frames, const model::SamplerParams& p) noexcept;

    // Hammer contact time in ms (felt compression: shorter for harder hits, harder felt, treble).
    static double contact_ms(float velocity, float hardness, int note) noexcept;

private:
    struct Loop {
        float* line = nullptr;
        int length = 2;
        int pos = 0;
        double thiran = 0.0;
        double th_x1 = 0.0;
        double th_y1 = 0.0;
        int stages = 0;
        double a = 0.0;
        std::array<double, dsp::piano::kMaxStages> ap_x1{};
        std::array<double, dsp::piano::kMaxStages> ap_y1{};
        double b0 = 0.0; // loss: y = b0·x − a1·y1
        double a1 = 0.0;
        double y1 = 0.0;
        double b0_damp = 0.0;
        double a1_damp = 0.0;
        double gain = 0.0; // excitation share
    };
    double excitation(int n) const noexcept;  // hammer pulse at sample n, minus its strike-point echo
    double step(Loop& l, double in) noexcept; // one sample: returns the delay line's output

    VoiceChain chain_;
    float* memory_ = nullptr;
    std::array<Loop, dsp::piano::kMaxLoops> loops_{};
    int loop_count_ = 0;
    float rate_ = 48000.0f;
    int note_ = 60;
    // Hammer
    int pulse_len_ = 1;
    int strike_delay_ = 1; // samples between the pulse and its reflection from the near end
    int age_ = 0;
    double pulse_amp_ = 0.0;
    // Damper
    bool has_damper_ = true;
    bool damped_ = false;
    double damp_step_ = 0.05;
    // Lifetime
    float level_ = 1.0f;
    float hold_ = 0.99f; // per chunk
    bool silent_ = false;
};

} // namespace phos::engine
