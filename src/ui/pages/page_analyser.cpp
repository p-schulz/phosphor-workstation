// Page A — SPECTRUM ANALYSER: the output as it plays (docs/screens.md §3). Live spectrum with peak
// hold on top, a frequency ruler, and a spectrogram below on the same frequency axis (newest line
// at the top, scrolling down). Option bar FLOOR, SCALE LOG/LIN, SPAN 3/6/12 s, RUN/HOLD; readouts
// for the strongest frequency and the frequency under the light pen. The audio comes from the
// engine's output tap (AppContext::pull_scope), which runs only while this page is shown.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "core/notes.h"
#include "dsp/spectrum.h"
#include "ui/layout.h"
#include "ui/pages/pages.h"
#include "ui/ui.h"
#include "ui/widgets.h"

namespace phos::ui {

namespace {

enum Field : int { kFloor, kScale, kSpan, kHold, kFieldCount };
constexpr std::array<std::string_view, 3> kFloors = {"-60", "-84", "-96"};
constexpr std::array<float, 3> kFloorDb = {-60.0f, -84.0f, -96.0f};
constexpr std::array<std::string_view, 2> kScales = {"LOG", "LIN"};
constexpr std::array<std::string_view, 3> kSpans = {"3S", "6S", "12S"};
constexpr std::array<double, 3> kSpanS = {3.0, 6.0, 12.0};
constexpr std::array<std::string_view, 2> kHolds = {"RUN", "HOLD"};
constexpr std::array<int, kFieldCount> kOptionCount = {3, 2, 3, 2};

constexpr std::size_t kFft = 4096;
constexpr double kLoHz = 20.0;
// Plot geometry: one column per pixel between kX0 and kX1; spectrum rows 5..10, ruler row 11,
// spectrogram rows 12..27 (one line per pixel row).
constexpr int kX0 = 30;
constexpr int kX1 = kCanvasW - 6;
constexpr int kW = kX1 - kX0;
constexpr int kSpecTop = 5 * kCellH + 2;
constexpr int kSpecBottom = 11 * kCellH - 2;
constexpr int kRulerY = 11 * kCellH;
constexpr int kGramTop = 12 * kCellH;
constexpr int kGramH = 28 * kCellH - kGramTop;

// 4 x 4 ordered dither (Bayer): thresholds 0..15.
constexpr std::array<int, 16> kBayer = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};

// Level 0..1 to an ink of the depth ramp, dithered between neighbouring steps.
std::uint8_t ramp_ink(float t, int x, int y) {
    if (t <= 0.0f) {
        return gfx::kInkBg;
    }
    // A gentle curve keeps quiet, dense material dark and lets the strong parts stand out.
    const float level = std::pow(std::min(t, 1.0f), 1.5f) * 6.0f;
    auto step = static_cast<int>(level);
    const auto frac = static_cast<int>((level - static_cast<float>(step)) * 16.0f);
    if (frac > kBayer[static_cast<std::size_t>((y & 3) * 4 + (x & 3))]) {
        ++step;
    }
    return step <= 0 ? static_cast<std::uint8_t>(gfx::kInkBg)
                     : static_cast<std::uint8_t>(gfx::kInkRamp1 + std::min(step, 6) - 1);
}

std::string hz_text(double hz) {
    char buf[24];
    if (hz >= 1000.0) {
        std::snprintf(buf, sizeof buf, "%.2f KHZ", hz / 1000.0);
    } else {
        std::snprintf(buf, sizeof buf, "%.1f HZ", hz);
    }
    return buf;
}

// "A4 +2" for a frequency: the nearest note and the offset in cents.
std::string note_text(double hz) {
    const double midi = 69.0 + 12.0 * std::log2(hz / 440.0);
    const auto note = static_cast<int>(std::lround(midi));
    if (note < 0 || note > 127) {
        return "";
    }
    char buf[24];
    std::snprintf(buf, sizeof buf, "%s %+d CT", note_name(note).c_str(),
                  static_cast<int>(std::lround((midi - note) * 100.0)));
    return buf;
}

class AnalyserPage final : public Page {
public:
    AnalyserPage() : spectrum_(kFft), cols_(kW), live_(kW, -200.0f), hold_(kW, -200.0f), gram_(kW * kGramH, -200.0f) {}

    std::string_view id() const override { return "A"; }
    std::string_view title() const override { return "SPECTRUM ANALYSER"; }
    bool has_fields() const override { return true; }

    void enter(Ui& ui) override {
        reset();
        pull(ui);
    }

    void update(const InputState& in, Ui& ui) override {
        pull(ui);
        pen_hz_ = -1.0;
        const bool over = in.pen_inside && in.pen_x >= kX0 && in.pen_x < kX1 &&
                          ((in.pen_y >= kSpecTop && in.pen_y < kSpecBottom) ||
                           (in.pen_y >= kGramTop && in.pen_y < kGramTop + kGramH));
        if (over) {
            pen_hz_ = dsp::axis_hz((in.pen_x - kX0) / kW, lo_hz(), hi_hz(), log_axis());
        }
    }

    bool on_key(const InputEvent& ev, Ui& ui) override {
        if (ev.type != InputEvent::Type::Key) {
            return false;
        }
        switch (ev.key) {
        case Key::Up:
            ui.set_focus(Focus::Command);
            return true;
        case Key::Tab:
        case Key::Down:
            focus_ = (focus_ + 1) % kFieldCount;
            return true;
        case Key::Left:
        case Key::Right:
            change(ev.key == Key::Right ? 1 : -1);
            return true;
        default:
            return false;
        }
    }

    void on_zone(int zone, int wheel, Ui&) override {
        focus_ = std::clamp(zone / 16, 0, kFieldCount - 1);
        if (wheel != 0) {
            change(wheel);
            return;
        }
        set(focus_, std::min(zone % 16, kOptionCount[static_cast<std::size_t>(focus_)] - 1));
    }

    void draw(gfx::Canvas& c, const Ui& ui) const override {
        widgets::centered_text(c, ui, 0, kCols, 2, "SPECTRUM ANALYSER");
        draw_options(c, ui);
        draw_readouts(c, ui);
        draw_spectrum(c, ui);
        draw_ruler(c, ui);
        draw_gram(c, ui);
        draw_status(c, ui);
    }

private:
    bool log_axis() const { return value_[kScale] == 0; }
    float floor_db() const { return kFloorDb[static_cast<std::size_t>(value_[kFloor])]; }
    double lo_hz() const { return log_axis() ? kLoHz : 0.0; }
    double hi_hz() const { return std::min(20000.0, rate_ > 0 ? rate_ * 0.5 : 20000.0); }
    // Samples between spectrogram lines: kGramH lines cover the span.
    std::size_t hop() const {
        const double r = rate_ > 0 ? rate_ : 48000.0;
        return static_cast<std::size_t>(std::max(64.0, r * kSpanS[static_cast<std::size_t>(value_[kSpan])] / kGramH));
    }

    void change(int dir) {
        const int n = kOptionCount[static_cast<std::size_t>(focus_)];
        set(focus_, (value_[static_cast<std::size_t>(focus_)] + dir + n) % n);
    }
    void set(int field, int value) {
        const int before = value_[static_cast<std::size_t>(field)];
        value_[static_cast<std::size_t>(field)] = value;
        if (before != value && (field == kScale || field == kSpan)) {
            reset(); // the stored lines were made for the other axis or speed
        }
    }

    void reset() {
        samples_.clear();
        next_ = 0;
        lines_ = 0;
        std::fill(live_.begin(), live_.end(), -200.0f);
        std::fill(hold_.begin(), hold_.end(), -200.0f);
        peak_ = {};
    }

    // Takes the new output from the tap and analyses it, one spectrogram line per hop.
    void pull(Ui& ui) {
        fresh_.clear();
        const std::uint32_t rate = ui.app().pull_scope(fresh_);
        if (rate != rate_) {
            rate_ = rate;
            reset();
        }
        if (rate_ == 0 || value_[kHold] == 1) {
            return; // no audio, or the picture is held: the tap is drained all the same
        }
        samples_.insert(samples_.end(), fresh_.begin(), fresh_.end());
        const std::size_t step = hop();
        // A long gap (or a headless render) can bring many hops at once: only the last screenful
        // of lines is analysed.
        const std::size_t max_lines = kGramH;
        if (samples_.size() > next_ + step * max_lines + kFft) {
            next_ = samples_.size() - step * max_lines;
        }
        const double rows_per_s = static_cast<double>(rate_) / static_cast<double>(step);
        const auto fall = static_cast<float>(48.0 / rows_per_s); // live curve: 48 dB/s release
        const auto sink = static_cast<float>(12.0 / rows_per_s); // peak hold: 12 dB/s
        // The PEAK numbers change five times a second: faster, the phosphor afterglow smears them.
        const auto readout_every = static_cast<std::size_t>(std::max(1.0, std::round(rows_per_s / 5.0)));
        while (next_ + step <= samples_.size()) {
            next_ += step;
            if (next_ < kFft) {
                continue; // no full window yet: zero padding in front would splatter across the spectrum
            }
            spectrum_.analyse(std::span<const float>(samples_.data() + next_ - kFft, kFft));
            spectrum_.columns(rate_, lo_hz(), hi_hz(), log_axis(), cols_);
            if (lines_ % readout_every == 0) {
                peak_ = spectrum_.peak(rate_, kLoHz, hi_hz());
            }
            const std::size_t line = lines_ % kGramH;
            std::copy(cols_.begin(), cols_.end(), gram_.begin() + static_cast<long>(line * kW));
            ++lines_;
            for (std::size_t x = 0; x < kW; ++x) {
                live_[x] = std::max(cols_[x], live_[x] - fall);
                hold_[x] = std::max(cols_[x], hold_[x] - sink);
            }
        }
        // Keep only what the next window needs.
        if (next_ > kFft) {
            const std::size_t drop = next_ - kFft;
            samples_.erase(samples_.begin(), samples_.begin() + static_cast<long>(drop));
            next_ -= drop;
        }
    }

    void draw_options(gfx::Canvas& c, const Ui& ui) const {
        c.rect(gfx::Rect{4, py(3) - 1, kCanvasW - 8, kCellH + 2}, gfx::kInkText);
        const bool fields = ui.focus() == Focus::Fields;
        auto focused = [&](int f) { return fields && focus_ == f; };
        int col = 1;
        widgets::text(c, ui, col, 3, "FLOOR:", gfx::kInkLabel);
        col = widgets::option_group(c, ui, col + 7, 3, kFloors, value_[kFloor], focused(kFloor), kFloor * 16) + 1;
        widgets::text(c, ui, col, 3, "SCALE:", gfx::kInkLabel);
        col = widgets::option_group(c, ui, col + 7, 3, kScales, value_[kScale], focused(kScale), kScale * 16) + 1;
        widgets::text(c, ui, col, 3, "SPAN:", gfx::kInkLabel);
        col = widgets::option_group(c, ui, col + 6, 3, kSpans, value_[kSpan], focused(kSpan), kSpan * 16) + 1;
        widgets::option_group(c, ui, col, 3, kHolds, value_[kHold], focused(kHold), kHold * 16);
    }

    void draw_readouts(gfx::Canvas& c, const Ui& ui) const {
        char buf[80];
        if (rate_ > 0 && peak_.db > floor_db() && peak_.hz > 0.0) {
            std::snprintf(buf, sizeof buf, "PEAK %s %s %.1f DB", hz_text(peak_.hz).c_str(), note_text(peak_.hz).c_str(),
                          static_cast<double>(peak_.db));
            widgets::text(c, ui, 1, 4, buf);
        } else {
            widgets::text(c, ui, 1, 4, "PEAK  --", gfx::kInkDim);
        }
        if (pen_hz_ > 0.0) {
            const std::string pen = "PEN " + hz_text(pen_hz_) + " " + note_text(pen_hz_);
            widgets::text(c, ui, kCols - 1 - static_cast<int>(pen.size()), 4, pen, gfx::kInkCursor);
        }
    }

    float level(float db) const { return (db - floor_db()) / -floor_db(); }

    void draw_spectrum(gfx::Canvas& c, const Ui& ui) const {
        const int h = kSpecBottom - kSpecTop;
        const float fl = floor_db();
        // dB grid every 12 dB, labelled every 24 dB.
        for (int db = 0; db >= static_cast<int>(fl); db -= 12) {
            const int y = kSpecTop + static_cast<int>(static_cast<float>(h) * static_cast<float>(db) / fl);
            c.dotted_line(kX0, y, kX1 - 1, y, 4, gfx::kInkGrid);
            if (db % 24 == 0) {
                widgets::small_text(c, ui, 2, y - 3, std::to_string(db), gfx::kInkDim);
            }
        }
        c.vline(kX0 - 1, kSpecTop, kSpecBottom, gfx::kInkGrid);
        if (rate_ == 0) {
            return;
        }
        auto y_of = [&](float db) {
            return kSpecTop + static_cast<int>(static_cast<float>(h) * std::clamp(1.0f - level(db), 0.0f, 1.0f));
        };
        for (int x = 0; x < kW; ++x) {
            const auto ux = static_cast<std::size_t>(x);
            const int top = y_of(live_[ux]);
            if (top < kSpecBottom) {
                for (int y = top + 1; y < kSpecBottom; ++y) {
                    // Filled area, brighter towards the curve.
                    const float t = 0.25f + 0.45f * static_cast<float>(kSpecBottom - y) / static_cast<float>(h);
                    c.set(kX0 + x, y, ramp_ink(t, x, y));
                }
                c.set(kX0 + x, top, gfx::kInkBright);
            }
            const int hy = y_of(hold_[ux]);
            if (hy < kSpecBottom && hy < top - 1) {
                c.set(kX0 + x, hy, gfx::kInkAccent);
            }
        }
        if (pen_hz_ > 0.0) {
            const int x = kX0 + static_cast<int>(dsp::axis_pos(pen_hz_, lo_hz(), hi_hz(), log_axis()) * kW);
            c.dotted_line(x, kSpecTop, x, kSpecBottom - 1, 2, gfx::kInkCursor);
        }
    }

    void draw_ruler(gfx::Canvas& c, const Ui& ui) const {
        c.hline(kX0, kX1 - 1, kRulerY, gfx::kInkText);
        auto x_of = [&](double hz) {
            return kX0 + static_cast<int>(std::lround(dsp::axis_pos(hz, lo_hz(), hi_hz(), log_axis()) * kW));
        };
        auto label = [&](double hz, const char* s) {
            const int x = x_of(hz);
            c.vline(x, kRulerY, kRulerY + 3, gfx::kInkText);
            const int w = static_cast<int>(std::string_view(s).size()) * 6;
            widgets::small_text(c, ui, std::clamp(x - w / 2, kX0 - 4, kX1 - w), kRulerY + 4, s, gfx::kInkLabel);
        };
        if (log_axis()) {
            for (double decade = 10.0; decade <= 10000.0; decade *= 10.0) { // minor ticks 1..9 per decade
                for (int m = 1; m <= 9; ++m) {
                    const double hz = decade * m;
                    if (hz >= kLoHz && hz <= hi_hz()) {
                        c.vline(x_of(hz), kRulerY, kRulerY + 1, gfx::kInkDim);
                    }
                }
            }
            constexpr std::array<std::pair<double, const char*>, 10> kLabels = {{{20, "20"},
                                                                                 {50, "50"},
                                                                                 {100, "100"},
                                                                                 {200, "200"},
                                                                                 {500, "500"},
                                                                                 {1000, "1K"},
                                                                                 {2000, "2K"},
                                                                                 {5000, "5K"},
                                                                                 {10000, "10K"},
                                                                                 {20000, "20K"}}};
            for (const auto& [hz, s] : kLabels) {
                if (hz <= hi_hz() + 1.0) {
                    label(hz, s);
                }
            }
        } else {
            for (int k = 0; k <= 10; ++k) {
                const double hz = 2000.0 * k;
                if (hz <= hi_hz() + 1.0) {
                    label(hz, k == 0 ? "0" : (std::to_string(2 * k) + "K").c_str());
                }
            }
        }
        widgets::small_text(c, ui, 2, kRulerY + 4, "HZ", gfx::kInkDim);
    }

    void draw_gram(gfx::Canvas& c, const Ui& ui) const {
        c.vline(kX0 - 1, kGramTop, kGramTop + kGramH - 1, gfx::kInkGrid);
        // Time scale: a tick every span / 3 (1, 2 or 4 s).
        const double span = kSpanS[static_cast<std::size_t>(value_[kSpan])];
        for (int k = 0; k <= 3; ++k) {
            const int y = kGramTop + std::min(kGramH - 1, kGramH * k / 3);
            c.hline(kX0 - 4, kX0 - 2, y, gfx::kInkDim);
            char buf[8];
            std::snprintf(buf, sizeof buf, k == 0 ? "0S" : "-%dS", static_cast<int>(span * k / 3));
            widgets::small_text(c, ui, 2, std::min(y, kGramTop + kGramH - 8), buf, gfx::kInkDim);
        }
        const std::size_t shown = std::min<std::size_t>(lines_, kGramH);
        for (std::size_t r = 0; r < shown; ++r) {
            const std::size_t line = (lines_ - 1 - r) % kGramH; // newest at the top
            const float* row = gram_.data() + line * kW;
            const int y = kGramTop + static_cast<int>(r);
            for (int x = 0; x < kW; ++x) {
                const std::uint8_t ink = ramp_ink(level(row[x]), x, y);
                if (ink != gfx::kInkBg) {
                    c.set(kX0 + x, y, ink);
                }
            }
        }
        if (pen_hz_ > 0.0) {
            const int x = kX0 + static_cast<int>(dsp::axis_pos(pen_hz_, lo_hz(), hi_hz(), log_axis()) * kW);
            c.dotted_line(x, kGramTop, x, kGramTop + kGramH - 1, 3, gfx::kInkCursor);
        }
    }

    void draw_status(gfx::Canvas& c, const Ui& ui) const {
        char buf[96];
        if (rate_ == 0) {
            std::snprintf(buf, sizeof buf, "NO AUDIO OUTPUT RUNNING. PAGE S STARTS THE DEVICE.");
            widgets::small_text(c, ui, kX0, py(28) + 2, buf, gfx::kInkWarn);
            return;
        }
        std::snprintf(buf, sizeof buf, "%s  OUTPUT, %zu-POINT FFT, %.1f HZ PER BIN, %.0f LINES/S",
                      value_[kHold] == 1 ? "HELD" : "LIVE", kFft, static_cast<double>(rate_) / kFft,
                      static_cast<double>(rate_) / static_cast<double>(hop()));
        widgets::small_text(c, ui, kX0, py(28) + 2, buf, gfx::kInkDim);
    }

    int focus_ = kFloor;
    std::array<int, kFieldCount> value_ = {1, 0, 1, 0}; // -84 dB, LOG, 6 s, RUN
    dsp::Spectrum spectrum_;
    std::vector<float> fresh_;
    std::vector<float> samples_;
    std::size_t next_ = 0; // end of the next analysis window in samples_
    std::uint32_t rate_ = 0;
    std::vector<float> cols_;
    std::vector<float> live_;
    std::vector<float> hold_;
    std::vector<float> gram_; // kGramH lines of kW columns (dB), ring
    std::size_t lines_ = 0;   // lines written so far
    dsp::Spectrum::Peak peak_;
    double pen_hz_ = -1.0;
};

} // namespace

std::unique_ptr<Page> make_analyser_page() { return std::make_unique<AnalyserPage>(); }

} // namespace phos::ui
