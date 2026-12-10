// docgen: data and screenshots for the manual (docs/manual, `manual` target).
//
//   docgen data <dir>    plot data (.dat, whitespace-separated with a header row, for pgfplots),
//                        computed with PHOSPHOR's own DSP code wherever the plot shows it
//   docgen shots <dir>   pages rendered headless in the PAPER theme (512 x 384 PNG)
//
// Run from the repository root (example projects and fixtures are found from there).

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <numbers>
#include <string>
#include <vector>

#include "dsp/adsr.h"
#include "dsp/analysis.h"
#include "dsp/fx.h"
#include "dsp/limiter.h"
#include "dsp/svf.h"
#include "engine/gb_voice.h"
#include "engine/synth_voice.h"
#include "engine/wavetables.h"
#include "gfx/image_io.h"
#include "gfx/palette.h"
#include "model/chip.h"
#include "model/fx.h"
#include "seq/timing.h"
#include "ui/commands.h"
#include "ui/layout.h"
#include "ui/page_catalog.h"
#include "ui/render.h"
#include "ui/ui.h"

namespace fs = std::filesystem;
using namespace phos;

namespace {

constexpr double kPi = std::numbers::pi;
constexpr double kRate = 48000.0;

// A data file: header row, then rows of numbers.
class Table {
public:
    Table(const fs::path& path, const std::string& header) : out_(path) {
        out_ << header << "\n";
        std::printf("  %s\n", path.filename().string().c_str());
    }
    void row(std::initializer_list<double> values) {
        bool first = true;
        for (const double v : values) {
            out_ << (first ? "" : " ") << (std::isfinite(v) ? v : -200.0);
            first = false;
        }
        out_ << "\n";
    }

private:
    std::ofstream out_;
};

double db(double x) { return 20.0 * std::log10(std::max(x, 1e-10)); }
double dbl(std::size_t v) { return static_cast<double>(v); }

// |H(e^jw)| of an impulse response at frequency hz (direct DFT at one frequency).
double response_at(const std::vector<float>& h, double hz, double rate) {
    std::complex<double> sum{0.0, 0.0};
    const double w = 2.0 * kPi * hz / rate;
    for (std::size_t n = 0; n < h.size(); ++n) {
        sum += static_cast<double>(h[n]) * std::polar(1.0, -w * static_cast<double>(n));
    }
    return std::abs(sum);
}

std::vector<float> svf_impulse(float cutoff, float reso, dsp::Svf::Mode mode, std::size_t n = 16384) {
    dsp::Svf f;
    f.set(cutoff, reso, static_cast<float>(kRate));
    std::vector<float> h(n);
    for (std::size_t i = 0; i < n; ++i) {
        h[i] = f.process(i == 0 ? 1.0f : 0.0f, mode);
    }
    return h;
}

// Analog prototype of the SVF, s normalised to the cutoff: LP 1 / (s^2 + k s + 1).
double analog_lp(double hz, double fc, double k) {
    const double w = hz / fc;
    return 1.0 / std::abs(std::complex<double>(1.0 - w * w, k * w));
}

double log_freq(int i, int n, double lo, double hi) { return lo * std::pow(hi / lo, static_cast<double>(i) / (n - 1)); }

// ---------------------------------------------------------------------------------------------

void svf_data(const fs::path& dir) {
    // Resonance 0 / 0.5 / 0.8 / 0.95 -> k = 2 / 1.025 / 0.44 / 0.1475.
    const std::array<float, 4> res = {0.0f, 0.5f, 0.8f, 0.95f};
    std::vector<std::vector<float>> lp;
    for (const float r : res) {
        lp.push_back(svf_impulse(1000.0f, r, dsp::Svf::Mode::LowPass));
    }
    Table t(dir / "svf_lp.dat", "f d0 d1 d2 d3 a0 a3");
    for (int i = 0; i < 240; ++i) {
        const double f = log_freq(i, 240, 20.0, 23900.0);
        t.row({f, db(response_at(lp[0], f, kRate)), db(response_at(lp[1], f, kRate)), db(response_at(lp[2], f, kRate)),
               db(response_at(lp[3], f, kRate)), db(analog_lp(f, 1000.0, 2.0)), db(analog_lp(f, 1000.0, 0.1475))});
    }
    // The three outputs at resonance 0.5.
    const auto hp = svf_impulse(1000.0f, 0.5f, dsp::Svf::Mode::HighPass);
    const auto bp = svf_impulse(1000.0f, 0.5f, dsp::Svf::Mode::BandPass);
    Table m(dir / "svf_modes.dat", "f lp hp bp");
    for (int i = 0; i < 240; ++i) {
        const double f = log_freq(i, 240, 20.0, 23900.0);
        m.row({f, db(response_at(lp[1], f, kRate)), db(response_at(hp, f, kRate)), db(response_at(bp, f, kRate))});
    }
    // Frequency warping: cutoff 10 kHz, digital (prewarped bilinear) against the analog prototype.
    const auto warp = svf_impulse(10000.0f, 0.0f, dsp::Svf::Mode::LowPass);
    Table w(dir / "svf_warp.dat", "f digital analog");
    for (int i = 0; i < 240; ++i) {
        const double f = log_freq(i, 240, 200.0, 23990.0);
        w.row({f, db(response_at(warp, f, kRate)), db(analog_lp(f, 10000.0, 2.0))});
    }
}

void envelope_data(const fs::path& dir) {
    // Attack 20 ms, decay 150 ms to 50 %, release 300 ms; key off at 400 ms.
    dsp::Adsr a;
    a.set(20.0f, 150.0f, 0.5f, 300.0f, static_cast<float>(kRate));
    a.gate_on();
    Table t(dir / "adsr.dat", "ms level db");
    for (int i = 0; i < 48 * 1000; ++i) {
        if (i == 48 * 400) {
            a.gate_off();
        }
        const float v = a.next();
        if (i % 48 == 0) {
            t.row({i / 48.0, v, db(v)});
        }
    }
    Table p(dir / "pan.dat", "pan left right power");
    for (int i = 0; i <= 100; ++i) {
        const double x = -1.0 + 2.0 * i / 100.0;
        const double th = (x + 1.0) * kPi / 4.0;
        const double l = std::cos(th) * std::numbers::sqrt2;
        const double r = std::sin(th) * std::numbers::sqrt2;
        p.row({x, l, r, l * l + r * r});
    }
}

void blep_data(const fs::path& dir) {
    // Saw at 2793.8 Hz (F7) at 48 kHz: naive 2t - 1 against the PolyBLEP oscillator of SYNTH.
    constexpr std::size_t n = 1 << 16;
    const double f0 = 2793.83;
    const double dt = f0 / kRate;
    std::vector<float> naive(n);
    std::vector<float> blep(n);
    double t = 0.0;
    std::uint32_t noise = 1;
    for (std::size_t i = 0; i < n; ++i) {
        naive[i] = static_cast<float>(2.0 * t - 1.0);
        blep[i] = engine::SynthVoice::osc(model::OscWave::Saw, t, dt, 0.5f, noise);
        t += dt;
        t -= std::floor(t);
    }
    auto spectrum = [&](const std::vector<float>& x) {
        std::vector<std::complex<double>> b(n);
        for (std::size_t i = 0; i < n; ++i) {
            const double w = 0.35875 - 0.48829 * std::cos(2 * kPi * dbl(i) / dbl(n)) + 0.14128 * std::cos(4 * kPi * dbl(i) / dbl(n)) -
                             0.01168 * std::cos(6 * kPi * dbl(i) / dbl(n));
            b[i] = {x[i] * w, 0.0};
        }
        dsp::fft(b);
        std::vector<double> mag(n / 2);
        for (std::size_t k = 0; k < n / 2; ++k) {
            mag[k] = std::abs(b[k]) * 2.0 / (0.35875 * n);
        }
        return mag;
    };
    const auto a = spectrum(naive);
    const auto b = spectrum(blep);
    Table s(dir / "blep_spectrum.dat", "f naive blep");
    constexpr std::size_t group = 16; // max over 16 bins (11.7 Hz): one point per 188 Hz
    for (std::size_t k = 0; k + group <= n / 2; k += group) {
        double ma = 0.0;
        double mb = 0.0;
        for (std::size_t j = k; j < k + group; ++j) {
            ma = std::max(ma, a[j]);
            mb = std::max(mb, b[j]);
        }
        s.row({dbl(k + group / 2) * kRate / dbl(n), db(ma), db(mb)});
    }
    Table r(dir / "polyblep.dat", "x residual");
    for (int i = -100; i <= 100; ++i) {
        const double x = i / 100.0; // in units of dt around the discontinuity
        const double ph = x < 0 ? 1.0 + x * 0.01 : x * 0.01;
        r.row({x, engine::SynthVoice::polyblep(ph, 0.01)});
    }
    Table m(dir / "mip.dat", "note hz harmonics");
    for (int note = 0; note <= 127; ++note) {
        const double hz = 440.0 * std::exp2((note - 69) / 12.0);
        m.row({static_cast<double>(note), hz, static_cast<double>(64 >> engine::WaveTables::level_for(hz, kRate / 2))});
    }
}

void interpolation_data(const fs::path& dir) {
    // Magnitude response of the interpolators at the worst fractional position (x = 0.5):
    // linear (1/2, 1/2) and 4-point Hermite (-1/16, 9/16, 9/16, -1/16).
    Table t(dir / "interp.dat", "f linear hermite");
    for (int i = 0; i <= 200; ++i) {
        const double w = kPi * i / 200.0; // 0..Nyquist
        const double lin = std::abs(std::cos(w / 2.0));
        const double her = std::abs(2.0 * (9.0 / 16.0 * std::cos(w / 2.0) - 1.0 / 16.0 * std::cos(1.5 * w)));
        t.row({i / 200.0, db(lin), db(her)});
    }
}

void gb_data(const fs::path& dir) {
    // Duty patterns (Pan Docs "Audio Registers"), two cycles of 8 steps.
    constexpr std::array<std::uint8_t, 4> kDuty = {0b00000001, 0b10000001, 0b10000111, 0b01111110};
    Table d(dir / "gb_duty.dat", "step d0 d1 d2 d3");
    for (int s = 0; s <= 16; ++s) {
        auto bit = [&](int k) { return static_cast<double>((kDuty[static_cast<std::size_t>(k)] >> (7 - s % 8)) & 1); };
        d.row({static_cast<double>(s), bit(0), bit(1), bit(2), bit(3)});
    }
    // DMG output high-pass: y = x - c, c <- x - k y  =>  H(z) = (1 - z^-1) / (1 - k z^-1).
    const double k = std::pow(0.999958, 4194304.0 / kRate);
    Table h(dir / "gb_hp.dat", "f mag");
    for (int i = 0; i < 160; ++i) {
        const double f = log_freq(i, 160, 1.0, 2000.0);
        const std::complex<double> z1 = std::polar(1.0, -2.0 * kPi * f / kRate);
        h.row({f, db(std::abs((1.0 - z1) / (1.0 - k * z1)))});
    }
    // A pulse note through the real GB voice: 40 ms held, key-off, the capacitor tail.
    model::GbParams p = model::default_gb(model::GbChannel::Pulse);
    p.macros = {};
    p.vibrato_cents = 0;
    p.env_pace = 0;
    engine::GbVoice v;
    v.start(p, 57, -1, static_cast<float>(kRate));
    std::vector<float> l(48 * 140, 0.0f);
    std::vector<float> r(l.size(), 0.0f);
    v.render(l.data(), r.data(), 48 * 40, p, 1.0, 1.0f, 1.0f, 1.0f);
    v.release();
    v.render(l.data() + 48 * 40, r.data() + 48 * 40, l.size() - 48 * 40, p, 1.0, 1.0f, 1.0f, 1.0f);
    Table o(dir / "gb_keyoff.dat", "ms out");
    for (std::size_t i = 48 * 20; i < l.size(); i += 2) {
        o.row({dbl(i) / 48.0, l[i]});
    }
}

void snes_data(const fs::path& dir) {
    // BRR prediction filters as recursive decoders: 1 / (1 - a1 z^-1 - a2 z^-2) (fullsnes "BRR").
    struct C {
        double a1, a2;
    };
    constexpr std::array<C, 3> kF = {{{15.0 / 16.0, 0.0}, {61.0 / 32.0, -15.0 / 16.0}, {115.0 / 64.0, -13.0 / 16.0}}};
    Table t(dir / "brr_filters.dat", "f f1 f2 f3");
    for (int i = 0; i <= 200; ++i) {
        const double f = 16000.0 * i / 200.0;
        const std::complex<double> z1 = std::polar(1.0, -2.0 * kPi * f / 32000.0);
        auto mag = [&](const C& c) { return db(1.0 / std::abs(1.0 - c.a1 * z1 - c.a2 * z1 * z1)); };
        t.row({f, mag(kF[0]), mag(kF[1]), mag(kF[2])});
    }
    // The S-DSP's 4-point Gaussian kernel, from its 512-entry table (fullsnes "BRR Pitch").
    Table g(dir / "gauss.dat", "x w");
    for (int i = -511; i <= 511; ++i) {
        const double x = i / 256.0;
        g.row({x, model::kSnesGauss[static_cast<std::size_t>(511 - std::abs(i))] / 2048.0});
    }
}

void window_data(const fs::path& dir) {
    // Window spectra (64 points, zero-padded 32x), normalised to 0 dB at DC; x in bins.
    constexpr std::size_t n = 64;
    constexpr std::size_t pad = 32;
    auto spectrum = [&](auto window) {
        std::vector<std::complex<double>> b(n * pad, {0.0, 0.0});
        double sum = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            const double w = window(2.0 * kPi * dbl(i) / dbl(n));
            b[i] = {w, 0.0};
            sum += w;
        }
        dsp::fft(b);
        std::vector<double> m(n * pad);
        for (std::size_t k = 0; k < n * pad; ++k) {
            m[k] = std::abs(b[k]) / sum;
        }
        return m;
    };
    const auto hann = spectrum([](double t) { return 0.5 - 0.5 * std::cos(t); });
    const auto bh = spectrum([](double t) {
        return 0.35875 - 0.48829 * std::cos(t) + 0.14128 * std::cos(2 * t) - 0.01168 * std::cos(3 * t);
    });
    Table t(dir / "windows.dat", "bin hann bh");
    for (std::size_t k = 0; k <= 16 * pad; ++k) {
        t.row({static_cast<double>(k) / pad, db(hann[k]), db(bh[k])});
    }
}

void timing_data(const fs::path& dir) {
    // Swing on a 1/16 grid (240 ticks at 960 PPQ): where each tick of a pair of steps lands.
    Table t(dir / "swing.dat", "tick s50 s58 s66 s75");
    for (int tick = 0; tick <= 480; tick += 4) {
        auto s = [&](int pct) {
            return static_cast<double>(seq::swing_tick(static_cast<std::uint32_t>(tick), 240, pct));
        };
        t.row({static_cast<double>(tick), s(50), s(58), s(66), s(75)});
    }
    // VAPOR 0..100 (engine/engine_mix.cpp, vapor_map).
    Table v(dir / "vapor.dat", "amount lp_hz plate_mix plate_decay wow hiss speed");
    for (int a = 0; a <= 100; a += 2) {
        const double x = a / 100.0;
        v.row({static_cast<double>(a), 20000.0 * std::pow(0.1, x), 0.4 * x, 0.5 + 0.45 * x, 0.8 * x, 0.6 * x,
               1.0 - 0.3 * x});
    }
}

void limiter_data(const fs::path& dir) {
    // A 200 Hz tone at -12 dBFS, +6 dBFS for 100 ms, then -12 dBFS again, through the master
    // limiter (ceiling -1 dBFS, release 80 ms).
    dsp::PeakLimiter lim;
    lim.prepare(static_cast<float>(kRate));
    lim.set_ceiling_db(-1.0f);
    lim.set_release_ms(80.0f);
    Table t(dir / "limiter.dat", "ms in out gain");
    float l = 0.0f;
    float r = 0.0f;
    for (int i = 0; i < 48 * 400; ++i) {
        const double ms = i / 48.0;
        const double a = (ms >= 100.0 && ms < 200.0) ? 2.0 : 0.25;
        const auto x = static_cast<float>(a * std::sin(2.0 * kPi * 200.0 * i / kRate));
        l = x;
        r = x;
        lim.process(&l, &r, 1);
        if (i % 24 == 0) {
            t.row({ms, x, l, std::abs(x) > 1e-6f ? std::min(1.0f, std::abs(l / x)) : 1.0});
        }
    }
}

void reverb_data(const fs::path& dir) {
    // Energy envelopes (5 ms RMS, dB) of an impulse through GATE (three modes) and PLATE, 100 % wet.
    auto ir = [&](model::FxType type, std::function<void(model::FxSlot&)> setup) {
        model::FxSlot slot = model::make_fx(type);
        setup(slot);
        auto unit = dsp::make_fx_unit(type, static_cast<float>(kRate));
        std::vector<float> l(48 * 1000, 0.0f);
        std::vector<float> r(l.size(), 0.0f);
        l[0] = r[0] = 1.0f;
        dsp::FxContext ctx;
        ctx.slot = &slot;
        for (std::size_t i = 0; i < l.size(); i += 256) {
            unit->process(l.data() + i, r.data() + i, std::min<std::size_t>(256, l.size() - i), ctx);
        }
        std::vector<double> env;
        for (std::size_t i = 0; i + 240 <= l.size(); i += 240) {
            double e = 0.0;
            for (std::size_t j = i; j < i + 240; ++j) {
                e += 0.5 * (l[j] * l[j] + r[j] * r[j]);
            }
            env.push_back(10.0 * std::log10(std::max(e / 240.0, 1e-12)));
        }
        return env;
    };
    auto gate = [&](int mode) {
        return ir(model::FxType::Gate,
                  [mode](model::FxSlot& s) { s.p = {static_cast<float>(mode), 300.0f, -24.0f, 9000.0f, 1.0f}; });
    };
    const auto g0 = gate(0);
    const auto g1 = gate(1);
    const auto g2 = gate(2);
    const auto pl = ir(model::FxType::Plate, [](model::FxSlot& s) { s.p = {0.7f, 0.4f, 0.0f, 1.0f, 1.0f}; });
    Table t(dir / "reverbs.dat", "ms gated nonlin reverse plate");
    for (std::size_t i = 0; i < g0.size(); ++i) {
        t.row({dbl(i) * 5.0, g0[i], g1[i], g2[i], pl[i]});
    }
}

void learn_data(const fs::path& dir) {
    // ABS controller value 0..127 on a log range (cutoff 20 Hz..20 kHz) and a linear one (-60..+12 dB).
    Table t(dir / "learn.dat", "cc cutoff volume");
    for (int v = 0; v <= 127; ++v) {
        const double u = v / 127.0;
        t.row({static_cast<double>(v), 20.0 * std::pow(1000.0, u), -60.0 + 72.0 * u});
    }
}

// LaTeX tables for the appendix, from the app's own verb table and page catalogue.
std::string tex(std::string_view s) {
    std::string out;
    for (const char c : s) {
        switch (c) {
        case '&':
        case '%':
        case '$':
        case '#':
        case '_':
        case '{':
        case '}':
            out += '\\';
            out += c;
            break;
        case '~':
            out += "\\textasciitilde{}";
            break;
        case '^':
            out += "\\textasciicircum{}";
            break;
        case '\\':
            out += "\\textbackslash{}";
            break;
        default:
            out += c;
        }
    }
    return out;
}

void reference_tex(const fs::path& dir) {
    std::ofstream c(dir / "commands.tex");
    for (const ui::VerbInfo& v : ui::verb_table()) {
        if (!v.milestone.empty()) {
            continue;
        }
        c << "\\texttt{" << tex(v.usage) << "} & " << tex(v.summary) << " \\\\\n";
    }
    c << "\\bottomrule\n"; // here: after an \input in a longtable, \bottomrule is misplaced
    std::ofstream p(dir / "pages.tex");
    for (const ui::PageInfo& i : ui::kPageCatalog) {
        p << "\\texttt{" << tex(i.id) << "} & " << tex(i.name) << " & \\texttt{" << tex(i.short_name) << "} \\\\\n";
    }
    p << "\\bottomrule\n";
    std::printf("  commands.tex\n  pages.tex\n");
}

// ---------------------------------------------------------------------------------------------

int shots(const fs::path& dir) {
    std::string error;
    const auto fonts = ui::load_fonts(PHOS_ASSET_DIR, &error);
    if (!fonts) {
        std::fprintf(stderr, "docgen: %s\n", error.c_str());
        return 1;
    }
    const gfx::Theme& paper = *gfx::find_theme("PAPER");
    const std::string ex = "examples/projects/";
    struct Shot {
        const char* file;
        const char* page;
        std::string project;
        int inst = -1;
        const char* view = "";
        const char* sample = "";
    };
    const std::vector<Shot> list = {
        {"page-1", "1", ""},
        {"page-s", "S", ""},
        {"page-h", "H", ""},
        {"page-3", "3", ""},
        {"page-3-out", "3", ex + "GB ADVENTURE.phosphor", -1, "OUT"},
        {"page-k", "K", ""},
        {"page-7", "7", ex + "VAPOR PLAZA.phosphor", 0},
        {"page-8", "8", "", -1, "", "tests/fixtures/loop_forward.wav"},
        {"page-7-sample", "7", "", -1, "", "tests/fixtures/loop_forward.wav"},
        {"page-5", "5", ex + "WAVEFORMS.phosphor", 6},
        {"page-5-drum", "5", ex + "GATED DRUMS.phosphor", 0},
        {"page-5-piano", "5", ex + "GRAND PIANO.phosphor", 0},
        {"page-4", "4", ex + "WAVEFORMS.phosphor", 14},
        {"page-6", "6", ex + "WAVEFORMS.phosphor", 14},
        {"page-0", "0", ex + "WAVEFORMS.phosphor", 14},
        {"page-d", "D", ex + "WAVEFORMS.phosphor", 14},
        {"page-d-turn", "D", ex + "WAVEFORMS.phosphor", 14, "TURN 35"},
        {"page-c-gb", "C", ex + "GB ADVENTURE.phosphor", 0},
        {"page-c-snes", "C", ex + "SNES FIELD.phosphor", 0},
        {"page-r", "R", ex + "GB ADVENTURE.phosphor"},
        {"page-m", "M", ex + "VAPOR PLAZA.phosphor"},
        {"page-l", "L", ex + "VAPOR PLAZA.phosphor"},
        {"page-a", "A", ex + "SNES FIELD.phosphor"},
    };
    for (const Shot& s : list) {
        ui::RenderRequest req;
        req.page = s.page;
        req.theme = "PAPER";
        req.project_path = s.project;
        req.instrument = s.inst;
        req.view = s.view;
        req.sample = s.sample;
        if (!s.project.empty()) {
            req.project_name = fs::path(s.project).stem().string();
        }
        const auto canvas = ui::render_page(req, *fonts, &error);
        if (!canvas) {
            std::fprintf(stderr, "docgen: page %s: %s\n", s.page, error.c_str());
            return 1;
        }
        gfx::write_png(dir / (std::string(s.file) + ".png"), gfx::canvas_to_rgb(*canvas, paper));
        std::printf("  %s.png\n", s.file);
    }

    // Page 3 MAP with a few learned controllers, as a user would make them.
    ui::HeadlessContext ctx;
    ui::DisplayProfile profile = ctx.profile();
    profile.theme = "PAPER";
    ctx.set_profile(profile);
    ui::Ui u(ctx, *fonts, ui::KeyMap::defaults(false));
    u.go_to_page("7");
    u.execute("LEARN");
    u.on_cc(0, 74, 64);
    u.go_to_page("M");
    u.execute("LEARN");
    u.on_cc(15, 16, 65);
    u.execute("MAP 2 REL");
    u.execute("LEARN PLAY");
    u.on_cc(15, 20, 127);
    u.execute("LEARN STOP");
    u.on_cc(15, 21, 127);
    u.execute("MAP");
    gfx::Canvas c(ui::kCanvasW, ui::kCanvasH);
    u.draw(c);
    u.draw(c);
    gfx::write_png(dir / "page-3-map.png", gfx::canvas_to_rgb(c, paper));
    std::printf("  page-3-map.png\n");
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fputs("usage: docgen data|shots <dir>\n", stderr);
        return 2;
    }
    const std::string mode = argv[1];
    const fs::path dir = argv[2];
    fs::create_directories(dir);
    if (mode == "shots") {
        return shots(dir);
    }
    if (mode != "data") {
        std::fputs("usage: docgen data|shots <dir>\n", stderr);
        return 2;
    }
    svf_data(dir);
    envelope_data(dir);
    blep_data(dir);
    interpolation_data(dir);
    gb_data(dir);
    snes_data(dir);
    window_data(dir);
    timing_data(dir);
    limiter_data(dir);
    reverb_data(dir);
    learn_data(dir);
    reference_tex(dir);
    return 0;
}
