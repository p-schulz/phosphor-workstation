#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

#include "io/snes.h"
#include "model/chip.h"
#include "model/sample_data.h"

using namespace phos;

namespace {

// A loud band-limited saw (a few harmonics): large values everywhere, so a filter-0 block can only
// store it coarsely.
std::vector<std::int16_t> saw_pcm(double period, std::size_t n) {
    std::vector<std::int16_t> pcm(n);
    for (std::size_t i = 0; i < n; ++i) {
        double v = 0.0;
        for (int h = 1; h <= 6; ++h) {
            v += std::sin(2.0 * std::numbers::pi * h * static_cast<double>(i) / period) / h;
        }
        pcm[i] = static_cast<std::int16_t>(std::lround(v * 14000.0));
    }
    return pcm;
}

// Largest decode error of the loop-start block on passes 2..5 (the decoder state comes from the
// sample end, as the DSP loops: fullsnes "Loop/End bits").
int loop_pass_error(const model::BrrSample& brr, const std::vector<std::int16_t>& pcm) {
    int old = 0;
    int older = 0;
    std::int16_t block[16];
    for (std::size_t b = 0; b < brr.blocks(); ++b) {
        model::brr_decode_block(brr.data.data() + b * 9, block, old, older);
    }
    int worst = 0;
    for (int pass = 2; pass <= 5; ++pass) {
        for (std::size_t b = static_cast<std::size_t>(brr.loop_block); b < brr.blocks(); ++b) {
            model::brr_decode_block(brr.data.data() + b * 9, block, old, older);
            if (b == static_cast<std::size_t>(brr.loop_block)) {
                for (std::size_t i = 0; i < 16; ++i) {
                    worst = std::max(worst, std::abs(block[i] - (pcm[b * 16 + i] >> 1)));
                }
            }
        }
    }
    return worst;
}

} // namespace

TEST_CASE("BRR loops decode accurately at the loop start on every pass", "[chip][snes]") {
    // 40-sample period: the loop (blocks 20..29, 160 samples) holds exactly 4 cycles.
    const auto pcm = saw_pcm(40.0, 480);
    const auto brr = model::brr_encode(pcm, 320, 32000);
    REQUIRE(brr.loop_block == 20);
    REQUIRE(brr.blocks() == 30);
    // The saw jumps right at the loop start: the worst case. A forced filter-0 block stores it in
    // steps of 2048 (error 959 on every pass: a click each time); encoded for both decoder
    // histories it is about half that, and the same on every pass.
    CHECK(loop_pass_error(brr, pcm) < 600);
}

TEST_CASE("SNES conversion keeps a loop start that is not on a block boundary", "[chip][snes]") {
    // 32 kHz source, period 40: the loop 100..260 is 4 cycles (10 blocks) but starts mid-block.
    const auto pcm = saw_pcm(40.0, 400);
    std::vector<float> left(pcm.size());
    for (std::size_t i = 0; i < pcm.size(); ++i) {
        left[i] = static_cast<float>(pcm[i]) / 32768.0f;
    }
    const auto sample = model::make_sample("SAW", "", 32000, left);
    model::SamplerParams sp;
    sp.loop = model::LoopMode::Forward;
    sp.loop_start = 100;
    sp.loop_end = 260;
    model::SnesParams snes;
    snes.source_rate = 32000;
    const auto brr = io::encode_for_snes(*sample, sp, snes);
    REQUIRE(brr);
    REQUIRE(brr->loop_block >= 0);
    // The loop is 160 frames long and its first frames are the source frames 100.. (within BRR error).
    CHECK(brr->frames() - static_cast<std::size_t>(brr->loop_block) * 16 == 160);
    const auto dec = model::brr_decode(*brr);
    int worst = 0;
    for (std::size_t k = 0; k < 16; ++k) {
        worst = std::max(worst, std::abs(dec[static_cast<std::size_t>(brr->loop_block) * 16 + k] - (pcm[100 + k] >> 1)));
    }
    CHECK(worst < 600);
}
