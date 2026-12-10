// Stereo image effects: WIDE (mid/side widener).

#include <algorithm>

#include "dsp/fx_units.h"

namespace phos::dsp {

namespace {

constexpr float kMaxDelayMs = 30.0f;
constexpr float kButterworth = 0.3f; // Svf resonance for k = sqrt(2), Q 0.707

} // namespace

WideFx::WideFx(float rate) : FxUnit(model::FxType::Wide, rate) {
    line_.allocate(static_cast<std::size_t>(rate * kMaxDelayMs * 0.001f) + 2);
}

void WideFx::reset() noexcept {
    line_.clear();
    bass_.reset();
}

// M = (L + R) / 2, S = (L - R) / 2. S' = WIDTH * S + SPACE * M delayed by TIME, high-passed at MONO Hz
// (12 dB/oct Butterworth) so the low end stays centred; out L = M + S', R = M - S'. The delayed mid in
// the side widens mono sources, which have no side to scale, and cancels again in L + R. The
// high-pass always runs and is faded in by mono_, so MONO 0 leaves the side bit-exact.
void WideFx::process(float* l, float* r, std::size_t frames, const FxContext& ctx) noexcept {
    const auto& p = ctx.slot->p;
    const float mono_hz = std::clamp(p[1], 0.0f, 500.0f);
    const float max_delay = static_cast<float>(line_.capacity() - 2);
    const float dwidth = width_.begin(std::clamp(p[0], 0.0f, 2.0f), frames);
    const float dspace = space_.begin(std::clamp(p[2], 0.0f, 1.0f), frames);
    const float ddelay =
        delay_.begin(std::clamp(std::clamp(p[3], 1.0f, kMaxDelayMs) * 0.001f * sample_rate(), 1.0f, max_delay), frames);
    const float dmono = mono_.begin(mono_hz > 0.0f ? 1.0f : 0.0f, frames);
    if (mono_hz > 0.0f) {
        bass_.set(mono_hz, kButterworth, sample_rate());
    }
    for (std::size_t i = 0; i < frames; ++i) {
        width_.value += dwidth;
        space_.value += dspace;
        delay_.value += ddelay;
        mono_.value += dmono;
        const float m = 0.5f * (l[i] + r[i]);
        float s = 0.5f * (l[i] - r[i]);
        line_.push(m);
        s = width_.value * s + space_.value * line_.read(delay_.value);
        const float hp = bass_.process(s, Svf::Mode::HighPass);
        s += mono_.value * (hp - s);
        l[i] = m + s;
        r[i] = m - s;
    }
}

} // namespace phos::dsp
