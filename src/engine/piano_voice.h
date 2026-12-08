#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "engine/piano_tables.h"
#include "engine/voice_chain.h"

namespace phos::engine {

// One PIANO note (PLAN.md §7.3, M12 K3): 2 or 3 waveguide string loops (delay line → loss filter →
// dispersion allpasses → Thiran allpass), excited by the commuted hammer-and-soundboard tables
// (M12 K4: two velocity layers crossfaded, minus their echo from the strike point), plus the key's
// thump, then the shared VoiceChain. String coefficients are copied at note-on; the excitation is
// read in place (resource()). Delay-line memory belongs to the VoicePool (attach()), sized at
// construction for A0 at 192 kHz.
class PianoVoice {
public:
    static constexpr int kLineFrames = 8192; // A0 at 192 kHz needs ~6980
    static constexpr std::size_t kMemoryFrames = static_cast<std::size_t>(kLineFrames) * dsp::piano::kMaxLoops;

    void attach(float* memory) noexcept { memory_ = memory; }
    void start(const model::SamplerParams& p, const model::PianoParams& pp, const PianoTables& tables, int note,
               float velocity, float rate, std::uint32_t seed) noexcept;
    // The hammer strikes this voice's strings again (same key, still sounding): the strings keep
    // vibrating, a new excitation is added and the damper lifts. Falls back to start() when the
    // key's strings changed (new tables with other delay lengths) or the voice is silent.
    void restrike(const model::SamplerParams& p, const model::PianoParams& pp, const PianoTables& tables,
                  float velocity, std::uint32_t seed) noexcept;
    void release() noexcept;
    void kill() noexcept { chain_.kill(); }
    bool active() const noexcept { return chain_.active() && !silent_; }
    bool releasing() const noexcept { return damped_; }
    float level() const noexcept { return chain_.level() * std::min(1.0f, level_); }
    int note() const noexcept { return note_; }
    // The excitation tables this voice reads (nullptr once it has read them all).
    const void* resource() const noexcept { return age_ < excite_until_ ? exc_ : nullptr; }

    void render(float* left, float* right, std::size_t frames, const model::SamplerParams& p) noexcept;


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
    void excite(const model::PianoParams& pp, const PianoKey& key, float velocity, std::uint32_t seed) noexcept;
    double excitation(int n) const noexcept;  // layer crossfade at sample n, minus its strike-point echo
    double step(Loop& l, double in) noexcept; // one sample: returns the delay line's output

    VoiceChain chain_;
    float* memory_ = nullptr;
    std::array<Loop, dsp::piano::kMaxLoops> loops_{};
    int loop_count_ = 0;
    float rate_ = 48000.0f;
    int note_ = 60;
    // Excitation
    const PianoExcitation* exc_ = nullptr;
    const float* layer0_ = nullptr;
    const float* layer1_ = nullptr;
    double w0_ = 1.0; // layer weights
    double w1_ = 0.0;
    int exc_len_ = 0;
    int strike_delay_ = 1; // samples between the pulse and its reflection from the near end
    int excite_until_ = 0;
    int age_ = 0;
    // Key and hammer thump (KEY NOISE)
    float thump_ = 0.0f;
    float thump_dec_ = 0.999f;
    float thump_lp_ = 0.0f;
    std::uint32_t noise_ = 1;
    // Damper
    bool has_damper_ = true;
    bool damped_ = false;
    double damp_step_ = 0.05;
    // Lifetime
    float level_ = 1.0f;
    float hold_ = 0.99f; // per chunk
    // Position in the current chunk and its peak: the grid runs from the note's start, not from each
    // render call, so the sound does not depend on the block size (offline = live).
    std::uint32_t chunk_pos_ = 0;
    float chunk_peak_ = 0.0f;
    bool silent_ = false;
};

} // namespace phos::engine
