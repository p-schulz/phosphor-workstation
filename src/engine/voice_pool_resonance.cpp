// PIANO resonance stages in the voice pool (PLAN.md §7.3, M12 K6): which instrument has one, what
// feeds it, and where it plays.

#include <algorithm>

#include "engine/voice_pool.h"

namespace phos::engine {

namespace {

constexpr float kResonanceSilence = 3e-5f; // -90 dB: a stage without voices is given up below this

bool resonates(const SamplerBlock& b) {
    return b.kind == model::InstrumentKind::Piano && b.piano_tables != nullptr && b.piano.resonance > 0.0f;
}

} // namespace

void VoicePool::begin_resonance(std::span<const SamplerBlock> blocks) noexcept {
    // Stages whose instrument stopped being a resonating PIANO fall silent at once.
    for (PianoResonance& r : resonance_) {
        const int slot = r.slot();
        if (slot >= 0 &&
            (slot >= static_cast<int>(blocks.size()) || !resonates(blocks[static_cast<std::size_t>(slot)]))) {
            slot_stage_[static_cast<std::size_t>(slot)] = -1;
            r.unbind();
        }
    }
    for (auto& s : resonance_sounding_) {
        s = {};
    }
    std::array<std::uint64_t, kInstrumentSlots> newest{}; // order of each instrument's newest voice
    for (const Voice& v : voices_) {
        if (v.stage == Stage::Off || v.kind != Kind::Piano || v.slot < 0 || v.slot >= static_cast<int>(blocks.size()) ||
            !resonates(blocks[static_cast<std::size_t>(v.slot)])) {
            continue;
        }
        const auto slot = static_cast<std::size_t>(v.slot);
        int stage = slot_stage_[slot];
        if (stage < 0) {
            for (int i = 0; i < kResonanceStages; ++i) {
                if (resonance_[static_cast<std::size_t>(i)].slot() < 0) {
                    resonance_[static_cast<std::size_t>(i)].bind(v.slot, v.bus);
                    slot_stage_[slot] = static_cast<std::int8_t>(i);
                    stage = i;
                    break;
                }
            }
            if (stage < 0) {
                continue; // every stage is taken: this instrument plays without one
            }
        }
        const auto st = static_cast<std::size_t>(stage);
        if (v.order > newest[slot]) { // the stage plays on the bus of the instrument's newest note
            newest[slot] = v.order;
            resonance_[st].set_bus(v.bus);
        }
        const int note = std::clamp(v.note, 0, 127);
        resonance_sounding_[st][static_cast<std::size_t>(note >> 6)] |= std::uint64_t{1} << (note & 63);
    }
    for (auto& in : resonance_in_) {
        in.fill(0.0f);
    }
}

void VoicePool::render_piano(Voice& v, float* left, float* right, std::size_t n, const SamplerBlock& b) noexcept {
    const int stage = v.slot >= 0 && v.slot < kInstrumentSlots ? slot_stage_[static_cast<std::size_t>(v.slot)] : -1;
    if (stage < 0) {
        v.pv.render(left, right, n, b.params);
        return;
    }
    // Rendered apart, so that its sound also drives the instrument's strings.
    std::array<float, 64> l{};
    std::array<float, 64> r{};
    n = std::min(n, l.size());
    v.pv.render(l.data(), r.data(), n, b.params);
    auto& in = resonance_in_[static_cast<std::size_t>(stage)];
    for (std::size_t i = 0; i < n; ++i) {
        left[i] += l[i];
        right[i] += r[i];
        in[i] += 0.5f * (l[i] + r[i]);
    }
}

void VoicePool::end_resonance(std::span<float* const> lefts, std::span<float* const> rights, std::size_t pos,
                              std::size_t n, std::span<const SamplerBlock> blocks) noexcept {
    for (std::size_t i = 0; i < resonance_.size(); ++i) {
        PianoResonance& r = resonance_[i];
        const int slot = r.slot();
        if (slot < 0) {
            continue;
        }
        const SamplerBlock& b = blocks[static_cast<std::size_t>(slot)];
        const auto bus = static_cast<std::size_t>(r.bus());
        r.render(resonance_in_[i].data(), lefts[bus] + pos, rights[bus] + pos, n, *b.piano_tables, b.piano.resonance,
                 pedal_down(r.bus()), resonance_sounding_[i]);
        const bool voices = resonance_sounding_[i][0] != 0 || resonance_sounding_[i][1] != 0;
        if (!voices && r.level() < kResonanceSilence) {
            slot_stage_[static_cast<std::size_t>(slot)] = -1;
            r.unbind();
        }
    }
}

} // namespace phos::engine
