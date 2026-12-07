#pragma once

#include <complex>
#include <cstddef>
#include <span>
#include <vector>

// Short-time spectrum for the analyser (Page A): Blackman-Harris window, radix-2 FFT, magnitude in dBFS (a
// full-scale sine reads 0 dB), and the mapping of bins onto display columns on a log or linear
// frequency axis. UI thread; allocates in the constructor only.
namespace phos::dsp {

// Frequency at position t (0..1) of an axis from lo_hz to hi_hz, and the inverse.
double axis_hz(double t, double lo_hz, double hi_hz, bool log_axis);
double axis_pos(double hz, double lo_hz, double hi_hz, bool log_axis);

class Spectrum {
public:
    explicit Spectrum(std::size_t size = 4096); // a power of two
    std::size_t size() const { return size_; }

    // Analyses the last size() samples of `frames`; with fewer, the front is zero-padded.
    void analyse(std::span<const float> frames);
    // dBFS per bin, 0..size()/2.
    std::span<const float> db() const { return db_; }

    struct Peak {
        double hz = 0.0;
        float db = -200.0f;
    };
    // Strongest bin between lo_hz and hi_hz, refined by a parabola through its neighbours (dB),
    // which also corrects the window's scalloping loss.
    Peak peak(double rate, double lo_hz, double hi_hz) const;

    // dB for `out.size()` columns spanning lo_hz..hi_hz: the strongest bin inside a column, or
    // interpolated between the two nearest bins where a column is narrower than a bin.
    void columns(double rate, double lo_hz, double hi_hz, bool log_axis, std::span<float> out) const;

private:
    std::size_t size_;
    std::vector<double> window_;
    double window_sum_ = 1.0;
    std::vector<std::complex<double>> buf_;
    std::vector<float> db_;
};

} // namespace phos::dsp
