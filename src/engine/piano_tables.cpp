#include "engine/piano_tables.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>
#include <vector>

#include "dsp/analysis.h"
#include "dsp/piano_hammer.h"

namespace phos::engine {

namespace piano = dsp::piano;

namespace {

// Per loop: detune in units of UNISON cents, T60 factor, excitation gain (fast, slow, fast).
constexpr std::array<double, piano::kMaxLoops> kDetune = {-0.5, 0.5, 0.1};
constexpr std::array<double, piano::kMaxLoops> kT60 = {0.45, 1.5, 0.45};
constexpr std::array<double, piano::kMaxLoops> kGain = {1.0, 0.3, 0.8};

constexpr double kTwoPi = 2.0 * std::numbers::pi;
constexpr double kBoardSeconds = 0.2; // soundboard response length in the excitation

std::size_t pow2_at_least(std::size_t n) {
    std::size_t p = 1;
    while (p < n) {
        p <<= 1;
    }
    return p;
}

} // namespace

int PianoExcitation::group_of(int note) {
    const int n = std::clamp(note, piano::kLowKey, piano::kHighKey) - piano::kLowKey; // 0..87
    return std::min(kGroups - 1, n * kGroups / 88);
}

int PianoExcitation::group_center(int group) { return piano::kLowKey + (2 * group + 1) * 88 / (2 * kGroups); }

std::shared_ptr<const PianoExcitation> build_piano_excitation(float hardness, float body, std::uint32_t rate) {
    const double fs = rate;
    // Hammer forces first: their longest decides the table length.
    std::vector<std::vector<float>> forces(
        static_cast<std::size_t>(PianoExcitation::kGroups * PianoExcitation::kLayers));
    std::size_t longest = 1;
    for (int g = 0; g < PianoExcitation::kGroups; ++g) {
        const int key = PianoExcitation::group_center(g);
        for (int l = 0; l < PianoExcitation::kLayers; ++l) {
            auto& f = forces[static_cast<std::size_t>(g * PianoExcitation::kLayers + l)];
            f = piano::hammer_force(
                piano::hammer_for_key(key, hardness, piano::layer_velocity(l, PianoExcitation::kLayers)), fs);
            longest = std::max(longest, f.size());
        }
    }
    const std::vector<float> board = piano::soundboard_response(fs, kBoardSeconds);
    auto ex = std::make_shared<PianoExcitation>();
    ex->rate = rate;
    ex->hardness = hardness;
    ex->body = body;
    ex->length = longest + board.size();
    ex->data.assign(ex->length * forces.size(), 0.0f);

    // Soundboard spectrum, normalised to an RMS magnitude of 1 over 100 Hz .. 3 kHz, so BODY changes
    // the colour, not the loudness.
    const std::size_t n_fft = pow2_at_least(ex->length);
    std::vector<std::complex<double>> board_fft(n_fft);
    for (std::size_t i = 0; i < board.size(); ++i) {
        board_fft[i] = board[i];
    }
    dsp::fft(board_fft);
    double sum = 0.0;
    int count = 0;
    for (std::size_t k = 1; k < n_fft / 2; ++k) {
        const double hz = static_cast<double>(k) * fs / static_cast<double>(n_fft);
        if (hz >= 100.0 && hz <= 3000.0) {
            sum += std::norm(board_fft[k]);
            ++count;
        }
    }
    const double board_norm = count > 0 && sum > 0.0 ? 1.0 / std::sqrt(sum / count) : 0.0;

    std::vector<std::complex<double>> buf(n_fft);
    const double wet = std::clamp(static_cast<double>(body), 0.0, 1.0);
    for (int g = 0; g < PianoExcitation::kGroups; ++g) {
        // Voicing: the loudest layer gets unit magnitude at the group's fundamental, so the scale is
        // even from bass to treble; softer layers keep their physical share. (By area alone the
        // treble, whose contact lasts about a period, would come out 20-35 dB too quiet: there the
        // returning string waves, not the felt, set the contact time.) The boost over unit area is
        // capped at 64 in case the fundamental falls on a spectral null.
        const auto& ff = forces[static_cast<std::size_t>(g * PianoExcitation::kLayers + PianoExcitation::kLayers - 1)];
        const double w1 = kTwoPi * 440.0 * std::exp2((PianoExcitation::group_center(g) - 69) / 12.0) / fs;
        double area = 0.0;
        std::complex<double> at_f1{};
        for (std::size_t i = 0; i < ff.size(); ++i) {
            area += ff[i];
            at_f1 += static_cast<double>(ff[i]) * std::polar(1.0, -w1 * static_cast<double>(i));
        }
        const double gain = std::max(std::abs(at_f1), area / 64.0);
        const double scale = gain > 0.0 ? 1.0 / gain : 0.0;
        for (int l = 0; l < PianoExcitation::kLayers; ++l) {
            const auto& f = forces[static_cast<std::size_t>(g * PianoExcitation::kLayers + l)];
            std::fill(buf.begin(), buf.end(), std::complex<double>{});
            for (std::size_t i = 0; i < f.size(); ++i) {
                buf[i] = f[i] * scale;
            }
            // Convolution with the soundboard: multiply spectra, inverse by conjugation.
            dsp::fft(buf);
            for (std::size_t k = 0; k < n_fft; ++k) {
                buf[k] = std::conj(buf[k] * board_fft[k] * board_norm);
            }
            dsp::fft(buf);
            float* out = ex->data.data() + static_cast<std::size_t>(g * PianoExcitation::kLayers + l) * ex->length;
            for (std::size_t i = 0; i < ex->length; ++i) {
                const double dry = i < f.size() ? f[i] * scale : 0.0;
                const double conv = buf[i].real() / static_cast<double>(n_fft);
                out[i] = static_cast<float>((1.0 - wet) * dry + wet * conv);
            }
        }
    }
    return ex;
}

double piano_target_hz(int note, const model::PianoParams& p) {
    const double cents = p.stretch ? piano::stretch_cents(note, p.inharm) : 0.0;
    return 440.0 * std::exp2((note - 69) / 12.0 + cents / 1200.0);
}

std::shared_ptr<const PianoTables> build_piano_tables(const model::PianoParams& p, std::uint32_t rate,
                                                      PianoCache& cache) {
    const double fs = rate;
    auto& dispersion = cache.dispersion;
    if (!dispersion || dispersion->rate != rate || dispersion->inharm != p.inharm || dispersion->stretch != p.stretch) {
        auto d = std::make_shared<PianoDispersion>();
        d->rate = rate;
        d->inharm = p.inharm;
        d->stretch = p.stretch;
        for (int n = piano::kLowKey; n <= piano::kHighKey; ++n) {
            d->keys[static_cast<std::size_t>(n)] =
                piano::design_dispersion(piano_target_hz(n, p), p.inharm * piano::inharmonicity(n), fs);
        }
        dispersion = std::move(d);
    }
    auto& excitation = cache.excitation;
    if (!excitation || excitation->rate != rate || excitation->hardness != p.hardness || excitation->body != p.body) {
        excitation = build_piano_excitation(p.hardness, p.body, rate);
    }
    auto t = std::make_shared<PianoTables>();
    t->excitation = excitation;
    // T60 at 4 kHz relative to the fundamental: BRIGHT 0 dull felt-and-wood, 1 a bright modern grand.
    const double hf_ratio = 0.04 + 0.3 * static_cast<double>(p.bright);
    for (int n = piano::kLowKey; n <= piano::kHighKey; ++n) {
        PianoKey& k = t->keys[static_cast<std::size_t>(n)];
        const int strings = piano::unison_strings(n);
        k.loops = std::max(2, strings);
        k.group = PianoExcitation::group_of(n);
        k.damper = n < 89;
        k.f1_hz = piano_target_hz(n, p);
        k.period = fs / k.f1_hz;
        const double t60 = piano::base_t60_s(n) * static_cast<double>(p.decay);
        double fast_gain = 0.0;
        for (int i = 0; i < k.loops; ++i) {
            const auto ii = static_cast<std::size_t>(i);
            const double spread = i < strings ? kDetune[ii] : 0.05; // polarisation loop of a single string
            const double f1 = k.f1_hz * std::exp2(spread * static_cast<double>(p.unison_cents) / 1200.0);
            k.s[ii] = piano::design_string(f1, dispersion->keys[static_cast<std::size_t>(n)], t60 * kT60[ii], hf_ratio,
                                           0.001 * static_cast<double>(p.damper_ms), fs);
            k.s[ii].gain = kGain[ii];
            fast_gain += kT60[ii] < 1.0 ? kGain[ii] : 0.0;
        }
        k.sympathetic = piano::design_string(k.f1_hz, piano::Dispersion{}, t60 * kT60[1], hf_ratio,
                                             0.001 * static_cast<double>(p.damper_ms), fs);
        // Input scale 1 − loop gain at the fundamental: a sine there builds up to its own level.
        k.sympathetic.gain = 1.0 - piano::loss_gain(k.sympathetic.loss.g, k.sympathetic.loss.a1, kTwoPi * k.f1_hz / fs);
        for (int i = 0; i < k.loops; ++i) { // the same loudness whatever the string count
            k.s[static_cast<std::size_t>(i)].gain /= fast_gain;
        }
    }
    return t;
}

} // namespace phos::engine
