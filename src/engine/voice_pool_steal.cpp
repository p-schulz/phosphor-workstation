// Voice allocation for the VoicePool (PLAN.md §6.5): stealing in the pool and within one
// instrument's polyphony, STRICT limits per kind, STRICT GB channels.

#include <algorithm>

#include "engine/voice_pool.h"

namespace phos::engine {

int VoicePool::pick_slot() noexcept {
    int released = -1;
    int quietest = -1;
    for (int i = 0; i < limit_; ++i) {
        const Voice& v = voices_[static_cast<std::size_t>(i)];
        if (v.stage == Stage::Off) {
            return i;
        }
        if (v.stage == Stage::Release &&
            (released < 0 || v.order < voices_[static_cast<std::size_t>(released)].order)) {
            released = i;
        }
        if (quietest < 0) {
            quietest = i;
        } else {
            const Voice& q = voices_[static_cast<std::size_t>(quietest)];
            const float lv = steal_level(v);
            const float lq = steal_level(q);
            if (lv < lq || (lv == lq && v.order < q.order)) {
                quietest = i;
            }
        }
    }
    ++steals_;
    return released >= 0 ? released : quietest;
}

VoicePool::Voice* VoicePool::steal_in_slot(int slot, int max) noexcept {
    int count = 0;
    Voice* released = nullptr;
    Voice* quietest = nullptr;
    float quiet_level = 0.0f;
    for (Voice& v : voices_) {
        if (v.stage == Stage::Off || v.kind == Kind::Test || v.slot != slot) {
            continue;
        }
        ++count;
        if (v.stage == Stage::Release && (!released || v.order < released->order)) {
            released = &v;
        }
        const float lv = steal_level(v);
        if (!quietest || lv < quiet_level || (lv == quiet_level && v.order < quietest->order)) {
            quietest = &v;
            quiet_level = lv;
        }
    }
    if (count < max) {
        return nullptr;
    }
    ++steals_;
    return released ? released : quietest;
}

void VoicePool::limit_kind(Kind kind, int max) noexcept {
    for (int guard = 0; guard < kMaxVoices; ++guard) {
        int count = 0;
        Voice* oldest = nullptr;
        for (Voice& v : voices_) {
            if (v.stage != Stage::Off && v.kind == kind) {
                ++count;
                if (!oldest || v.order < oldest->order) {
                    oldest = &v;
                }
            }
        }
        if (count < max || !oldest) {
            return;
        }
        oldest->stage = Stage::Off;
        oldest->sv.kill();
        oldest->wv.kill();
        oldest->snes.kill();
        ++steals_;
    }
}

int VoicePool::gb_channel_for(model::GbChannel c, Voice*& owner_out) noexcept {
    auto owner = [&](int ch) -> Voice* {
        for (Voice& v : voices_) {
            if (v.stage != Stage::Off && v.kind == Kind::Gb && v.gb_channel == ch) {
                return &v;
            }
        }
        return nullptr;
    };
    int ch = c == model::GbChannel::Wave ? 2 : c == model::GbChannel::Noise ? 3 : 0;
    if (c == model::GbChannel::Pulse) {
        // Pulse 1 or 2: a free one, else the one whose note started first.
        Voice* a = owner(0);
        Voice* b = owner(1);
        ch = !a ? 0 : !b ? 1 : (a->order <= b->order ? 0 : 1);
    }
    owner_out = owner(ch);
    if (owner_out) {
        ++steals_; // the old note ends; its voice plays on with the new one
    }
    return ch;
}

} // namespace phos::engine
