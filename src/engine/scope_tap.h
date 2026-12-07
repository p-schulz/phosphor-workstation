#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "core/spsc_ring.h"

namespace phos::engine {

// Output tap for the spectrum analyser (Page A): the final mono mix (after the master chain and
// limiter) in blocks of kFrames, pushed only while the UI keeps it enabled. Audio thread: push();
// UI thread: set_enabled() and pop(). Preallocated; a full queue drops blocks (the UI catches up).
class ScopeTap {
public:
    static constexpr std::size_t kFrames = 256;
    struct Block {
        std::array<float, kFrames> mono;
    };

    void set_enabled(bool on) noexcept { enabled_.store(on, std::memory_order_relaxed); }
    bool enabled() const noexcept { return enabled_.load(std::memory_order_relaxed); }

    // Audio thread: `out` holds frames * channels interleaved samples.
    void push(const float* out, std::uint32_t frames, std::uint32_t channels) noexcept {
        if (!enabled() || channels == 0) {
            fill_ = 0;
            return;
        }
        const float scale = channels >= 2 ? 0.5f : 1.0f;
        for (std::uint32_t i = 0; i < frames; ++i) {
            const float* f = out + static_cast<std::size_t>(i) * channels;
            acc_.mono[fill_++] = channels >= 2 ? (f[0] + f[1]) * scale : f[0];
            if (fill_ == kFrames) {
                ring_.push(acc_); // full: dropped
                fill_ = 0;
            }
        }
    }

    bool pop(Block& out) noexcept { return ring_.pop(out); }

private:
    std::atomic<bool> enabled_{false};
    SpscRing<Block, 64> ring_; // 64 x 256 frames: 0.34 s at 48 kHz
    Block acc_{};
    std::size_t fill_ = 0;
};

} // namespace phos::engine
