#include "model/chip.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace phos::model {

// fullsnes, "SNES APU DSP BRR Pitch", 4-Point Gaussian Interpolation: the Gauss table (hex).
const std::array<std::int16_t, 512> kSnesGauss = {
    0x000, 0x000, 0x000, 0x000, 0x000, 0x000, 0x000, 0x000, 0x000, 0x000, 0x000, 0x000, 0x000, 0x000, 0x000, 0x000,
    0x001, 0x001, 0x001, 0x001, 0x001, 0x001, 0x001, 0x001, 0x001, 0x001, 0x001, 0x002, 0x002, 0x002, 0x002, 0x002,
    0x002, 0x002, 0x003, 0x003, 0x003, 0x003, 0x003, 0x004, 0x004, 0x004, 0x004, 0x004, 0x005, 0x005, 0x005, 0x005,
    0x006, 0x006, 0x006, 0x006, 0x007, 0x007, 0x007, 0x008, 0x008, 0x008, 0x009, 0x009, 0x009, 0x00A, 0x00A, 0x00A,
    0x00B, 0x00B, 0x00B, 0x00C, 0x00C, 0x00D, 0x00D, 0x00E, 0x00E, 0x00F, 0x00F, 0x00F, 0x010, 0x010, 0x011, 0x011,
    0x012, 0x013, 0x013, 0x014, 0x014, 0x015, 0x015, 0x016, 0x017, 0x017, 0x018, 0x018, 0x019, 0x01A, 0x01B, 0x01B,
    0x01C, 0x01D, 0x01D, 0x01E, 0x01F, 0x020, 0x020, 0x021, 0x022, 0x023, 0x024, 0x024, 0x025, 0x026, 0x027, 0x028,
    0x029, 0x02A, 0x02B, 0x02C, 0x02D, 0x02E, 0x02F, 0x030, 0x031, 0x032, 0x033, 0x034, 0x035, 0x036, 0x037, 0x038,
    0x03A, 0x03B, 0x03C, 0x03D, 0x03E, 0x040, 0x041, 0x042, 0x043, 0x045, 0x046, 0x047, 0x049, 0x04A, 0x04C, 0x04D,
    0x04E, 0x050, 0x051, 0x053, 0x054, 0x056, 0x057, 0x059, 0x05A, 0x05C, 0x05E, 0x05F, 0x061, 0x063, 0x064, 0x066,
    0x068, 0x06A, 0x06B, 0x06D, 0x06F, 0x071, 0x073, 0x075, 0x076, 0x078, 0x07A, 0x07C, 0x07E, 0x080, 0x082, 0x084,
    0x086, 0x089, 0x08B, 0x08D, 0x08F, 0x091, 0x093, 0x096, 0x098, 0x09A, 0x09C, 0x09F, 0x0A1, 0x0A3, 0x0A6, 0x0A8,
    0x0AB, 0x0AD, 0x0AF, 0x0B2, 0x0B4, 0x0B7, 0x0BA, 0x0BC, 0x0BF, 0x0C1, 0x0C4, 0x0C7, 0x0C9, 0x0CC, 0x0CF, 0x0D2,
    0x0D4, 0x0D7, 0x0DA, 0x0DD, 0x0E0, 0x0E3, 0x0E6, 0x0E9, 0x0EC, 0x0EF, 0x0F2, 0x0F5, 0x0F8, 0x0FB, 0x0FE, 0x101,
    0x104, 0x107, 0x10B, 0x10E, 0x111, 0x114, 0x118, 0x11B, 0x11E, 0x122, 0x125, 0x129, 0x12C, 0x130, 0x133, 0x137,
    0x13A, 0x13E, 0x141, 0x145, 0x148, 0x14C, 0x150, 0x153, 0x157, 0x15B, 0x15F, 0x162, 0x166, 0x16A, 0x16E, 0x172,
    0x176, 0x17A, 0x17D, 0x181, 0x185, 0x189, 0x18D, 0x191, 0x195, 0x19A, 0x19E, 0x1A2, 0x1A6, 0x1AA, 0x1AE, 0x1B2,
    0x1B7, 0x1BB, 0x1BF, 0x1C3, 0x1C8, 0x1CC, 0x1D0, 0x1D5, 0x1D9, 0x1DD, 0x1E2, 0x1E6, 0x1EB, 0x1EF, 0x1F3, 0x1F8,
    0x1FC, 0x201, 0x205, 0x20A, 0x20F, 0x213, 0x218, 0x21C, 0x221, 0x226, 0x22A, 0x22F, 0x233, 0x238, 0x23D, 0x241,
    0x246, 0x24B, 0x250, 0x254, 0x259, 0x25E, 0x263, 0x267, 0x26C, 0x271, 0x276, 0x27B, 0x280, 0x284, 0x289, 0x28E,
    0x293, 0x298, 0x29D, 0x2A2, 0x2A6, 0x2AB, 0x2B0, 0x2B5, 0x2BA, 0x2BF, 0x2C4, 0x2C9, 0x2CE, 0x2D3, 0x2D8, 0x2DC,
    0x2E1, 0x2E6, 0x2EB, 0x2F0, 0x2F5, 0x2FA, 0x2FF, 0x304, 0x309, 0x30E, 0x313, 0x318, 0x31D, 0x322, 0x326, 0x32B,
    0x330, 0x335, 0x33A, 0x33F, 0x344, 0x349, 0x34E, 0x353, 0x357, 0x35C, 0x361, 0x366, 0x36B, 0x370, 0x374, 0x379,
    0x37E, 0x383, 0x388, 0x38C, 0x391, 0x396, 0x39B, 0x39F, 0x3A4, 0x3A9, 0x3AD, 0x3B2, 0x3B7, 0x3BB, 0x3C0, 0x3C5,
    0x3C9, 0x3CE, 0x3D2, 0x3D7, 0x3DC, 0x3E0, 0x3E5, 0x3E9, 0x3ED, 0x3F2, 0x3F6, 0x3FB, 0x3FF, 0x403, 0x408, 0x40C,
    0x410, 0x415, 0x419, 0x41D, 0x421, 0x425, 0x42A, 0x42E, 0x432, 0x436, 0x43A, 0x43E, 0x442, 0x446, 0x44A, 0x44E,
    0x452, 0x455, 0x459, 0x45D, 0x461, 0x465, 0x468, 0x46C, 0x470, 0x473, 0x477, 0x47A, 0x47E, 0x481, 0x485, 0x488,
    0x48C, 0x48F, 0x492, 0x496, 0x499, 0x49C, 0x49F, 0x4A2, 0x4A6, 0x4A9, 0x4AC, 0x4AF, 0x4B2, 0x4B5, 0x4B7, 0x4BA,
    0x4BD, 0x4C0, 0x4C3, 0x4C5, 0x4C8, 0x4CB, 0x4CD, 0x4D0, 0x4D2, 0x4D5, 0x4D7, 0x4D9, 0x4DC, 0x4DE, 0x4E0, 0x4E3,
    0x4E5, 0x4E7, 0x4E9, 0x4EB, 0x4ED, 0x4EF, 0x4F1, 0x4F3, 0x4F5, 0x4F6, 0x4F8, 0x4FA, 0x4FB, 0x4FD, 0x4FF, 0x500,
    0x502, 0x503, 0x504, 0x506, 0x507, 0x508, 0x50A, 0x50B, 0x50C, 0x50D, 0x50E, 0x50F, 0x510, 0x511, 0x511, 0x512,
    0x513, 0x514, 0x514, 0x515, 0x516, 0x516, 0x517, 0x517, 0x517, 0x518, 0x518, 0x518, 0x518, 0x518, 0x519, 0x519,
};

// fullsnes, "ADSR/Gain (and Noise) Rates": samples (at 32000 Hz) per step; rate 0 = stopped.
const std::array<std::uint16_t, 32> kSnesRates = {0,   2048, 1536, 1280, 1024, 768, 640, 512, 384, 320, 256,
                                                  192, 160,  128,  96,   80,   64,  48,  40,  32,  24,  20,
                                                  16,  12,   10,   8,    6,    5,   4,   3,   2,   1};

// ---------------------------------------------------------------------------------------------
// Game Boy (Pan Docs "Audio Registers")
// ---------------------------------------------------------------------------------------------
double gb_pulse_hz(int period) { return 131072.0 / (2048 - std::clamp(period, 0, 2047)); }
double gb_wave_hz(int period) { return 65536.0 / (2048 - std::clamp(period, 0, 2047)); }
double gb_noise_hz(int divider, int shift) {
    const double d = divider == 0 ? 0.5 : divider;
    return 262144.0 / (d * std::exp2(shift));
}
int gb_pulse_period(double hz) { return std::clamp(static_cast<int>(std::lround(2048.0 - 131072.0 / hz)), 0, 2047); }
int gb_wave_period(double hz) { return std::clamp(static_cast<int>(std::lround(2048.0 - 65536.0 / hz)), 0, 2047); }

GbParams default_gb(GbChannel channel) {
    GbParams p;
    p.channel = channel;
    // Wave 0: a triangle; wave 1: a saw; wave 2: a square-ish organ; the rest copy wave 0.
    for (int i = 0; i < 32; ++i) {
        const auto idx = static_cast<std::size_t>(i);
        p.waves[0][idx] = static_cast<std::uint8_t>(i < 16 ? i : 31 - i);
        p.waves[1][idx] = static_cast<std::uint8_t>(i / 2);
        p.waves[2][idx] = static_cast<std::uint8_t>(i % 16 < 8 ? 13 : 3);
    }
    for (std::size_t w = 3; w < p.waves.size(); ++w) {
        p.waves[w] = p.waves[0];
    }
    switch (channel) {
    case GbChannel::Pulse:
        // A typical lead: volume falls a little after the attack, duty alternates 50 / 25 %.
        p.macros[kMacroVolume] = GbMacro{{15, 14, 13, 12, 11, 10, 10, 9}, 7, -1};
        p.macros[kMacroDuty] = GbMacro{{2, 2, 1}, 2, -1};
        p.vibrato_cents = 15;
        p.vibrato_delay = 12;
        break;
    case GbChannel::Wave:
        p.wave_level = 1;
        break;
    case GbChannel::Noise:
        p.env_pace = 2; // short decaying hit
        break;
    }
    return p;
}

// ---------------------------------------------------------------------------------------------
// BRR (fullsnes "SNES APU DSP BRR Samples")
// ---------------------------------------------------------------------------------------------
namespace {

// Filter prediction with the exact integer formulas (SAR = arithmetic shift right).
int predict(int filter, int old, int older) {
    switch (filter) {
    case 1:
        return old + ((-old) >> 4);
    case 2:
        return old * 2 + ((-old * 3) >> 5) - older + (older >> 4);
    case 3:
        return old * 2 + ((-old * 13) >> 6) - older + ((older * 3) >> 4);
    default:
        return 0;
    }
}

// sample = (nibble SHL shift) SAR 1; shift 13..15 behaves like shift 12 with nibble SAR 3.
int expand(int nibble, int shift) {
    if (shift > 12) {
        return ((nibble >> 3) << 12) >> 1;
    }
    return (nibble << shift) >> 1;
}

// Clamp to 16 bits, then the 15-bit clip with its documented wrap-around.
int clip(int v) {
    v = std::clamp(v, -0x8000, 0x7FFF);
    return static_cast<std::int16_t>(static_cast<std::uint16_t>(v << 1)) >> 1;
}

} // namespace

void brr_decode_block(const std::uint8_t* b, std::int16_t out[16], int& old, int& older) {
    const int shift = b[0] >> 4;
    const int filter = (b[0] >> 2) & 3;
    for (int i = 0; i < 16; ++i) {
        const int byte = b[1 + i / 2];
        int nibble = i % 2 == 0 ? byte >> 4 : byte & 0x0F;
        nibble = nibble >= 8 ? nibble - 16 : nibble;
        const int v = clip(expand(nibble, shift) + predict(filter, old, older));
        out[i] = static_cast<std::int16_t>(v);
        older = old;
        old = v;
    }
}

std::vector<std::int16_t> brr_decode(const BrrSample& s) {
    std::vector<std::int16_t> out(s.frames());
    int old = 0;
    int older = 0;
    for (std::size_t blk = 0; blk < s.blocks(); ++blk) {
        brr_decode_block(s.data.data() + blk * 9, out.data() + blk * 16, old, older);
    }
    return out;
}

namespace {

// Decoder states a block is encoded against: one, and from the loop start on two (the first pass
// enters the loop from the block before it, every later pass from the sample end).
struct BrrPaths {
    int n = 1;
    std::array<int, 2> old{};
    std::array<int, 2> older{};
};

// Encodes one block: every filter (only 0 when `filter0`) and shift 0..12; per sample the nibble
// with the least squared error summed over the paths (candidates: each path's rounded ideal nibble
// and its neighbours). Both paths count equally: the end of the first pass is where the second
// pass enters, so the first pass must stay as precise as the later ones. Writes the best block to `out`, advances `st`
// and returns its error.
double encode_block(const int target[16], bool filter0, BrrPaths& st, std::uint8_t out[9]) {
    double best_err = std::numeric_limits<double>::max();
    BrrPaths best_st = st;
    for (int filter = 0; filter < (filter0 ? 1 : 4); ++filter) {
        for (int shift = 0; shift <= 12; ++shift) {
            std::uint8_t cand[9] = {static_cast<std::uint8_t>(shift << 4 | filter << 2)};
            BrrPaths p = st;
            double err = 0.0;
            for (int i = 0; i < 16 && err < best_err; ++i) {
                std::array<int, 2> pred{};
                for (int k = 0; k < p.n; ++k) {
                    pred[static_cast<std::size_t>(k)] =
                        predict(filter, p.old[static_cast<std::size_t>(k)], p.older[static_cast<std::size_t>(k)]);
                }
                int nibble = 0;
                double nibble_err = std::numeric_limits<double>::max();
                std::array<int, 2> vals{};
                for (int k = 0; k < p.n; ++k) {
                    // Invert expand(): nibble ~ residual * 2 / 2^shift, rounded, -8..7.
                    const int residual = target[i] - pred[static_cast<std::size_t>(k)];
                    const int r =
                        static_cast<int>(std::lround(std::ldexp(static_cast<double>(residual) * 2.0, -shift)));
                    for (int c = std::max(-8, r - 1); c <= std::min(7, r + 1); ++c) {
                        std::array<int, 2> v{};
                        double e = 0.0;
                        for (int q = 0; q < p.n; ++q) {
                            const auto uq = static_cast<std::size_t>(q);
                            v[uq] = clip(expand(c, shift) + pred[uq]); // rounding can overflow: neighbours too
                            const double d = v[uq] - target[i];
                            e += d * d;
                        }
                        if (e < nibble_err) {
                            nibble_err = e;
                            nibble = c;
                            vals = v;
                        }
                    }
                }
                err += nibble_err;
                cand[1 + i / 2] |= static_cast<std::uint8_t>((nibble & 0x0F) << (i % 2 == 0 ? 4 : 0));
                for (int k = 0; k < p.n; ++k) {
                    const auto uk = static_cast<std::size_t>(k);
                    p.older[uk] = p.old[uk];
                    p.old[uk] = vals[uk];
                }
            }
            if (err < best_err) {
                best_err = err;
                std::copy(cand, cand + 9, out);
                best_st = p;
            }
        }
    }
    st = best_st;
    return best_err;
}

} // namespace

BrrSample brr_encode(const std::vector<std::int16_t>& pcm, int loop_start, int source_rate) {
    BrrSample s;
    s.source_rate = source_rate;
    const std::size_t blocks = std::max<std::size_t>(1, (pcm.size() + 15) / 16);
    s.loop_block = loop_start >= 0 ? std::min(static_cast<int>(blocks) - 1, loop_start / 16) : -1;
    s.data.assign(blocks * 9, 0);
    // The DSP holds 15-bit samples: the target is the input halved.
    std::vector<int> target(blocks * 16, 0);
    for (std::size_t i = 0; i < pcm.size(); ++i) {
        target[i] = pcm[i] >> 1;
    }
    // A loop is entered from the sample end on every pass after the first: the blocks from the loop
    // start on are encoded for both decoder histories. The end state is first guessed from the
    // input, then taken from the previous encoding pass until it no longer changes (it settles in a
    // few passes; at most 8).
    int end_old = target[blocks * 16 - 1];
    int end_older = target[blocks * 16 - 2];
    const int passes = s.loop_block >= 0 ? 8 : 1;
    BrrPaths at_loop; // decoder state entering the loop block from before (the same in every pass)
    for (int pass = 0; pass < passes; ++pass) {
        BrrPaths st = pass > 0 ? at_loop : BrrPaths{};
        for (std::size_t blk = pass > 0 ? static_cast<std::size_t>(s.loop_block) : 0; blk < blocks; ++blk) {
            if (static_cast<int>(blk) == s.loop_block) {
                at_loop = st;
                st.n = 2;
                st.old[1] = end_old;
                st.older[1] = end_older;
            }
            // The first block uses filter 0: the decoder history at key-on is unknown (fullsnes "BRR Notes").
            encode_block(target.data() + blk * 16, blk == 0, st, s.data.data() + blk * 9);
        }
        const int new_old = st.old[static_cast<std::size_t>(st.n - 1)];
        const int new_older = st.older[static_cast<std::size_t>(st.n - 1)];
        if (new_old == end_old && new_older == end_older) {
            break; // the loop path ends where it was assumed to start: settled
        }
        end_old = new_old;
        end_older = new_older;
    }
    // Flags on the last block: end+loop (3) or end+mute (1).
    s.data[(blocks - 1) * 9] |= static_cast<std::uint8_t>(s.loop_block >= 0 ? 3 : 1);
    return s;
}

} // namespace phos::model
