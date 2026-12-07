#include "dsp/spectrum.h"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "dsp/analysis.h"

namespace phos::dsp {

double axis_hz(double t, double lo_hz, double hi_hz, bool log_axis) {
    return log_axis ? lo_hz * std::pow(hi_hz / lo_hz, t) : lo_hz + (hi_hz - lo_hz) * t;
}

double axis_pos(double hz, double lo_hz, double hi_hz, bool log_axis) {
    if (log_axis) {
        return std::log(std::max(hz, 1e-9) / lo_hz) / std::log(hi_hz / lo_hz);
    }
    return (hz - lo_hz) / (hi_hz - lo_hz);
}

Spectrum::Spectrum(std::size_t size) : size_(size), window_(size), buf_(size), db_(size / 2 + 1, -200.0f) {
    window_sum_ = 0.0;
    for (std::size_t i = 0; i < size_; ++i) {
        // 4-term Blackman-Harris: side lobes below -92 dB, so a tone stays a narrow line down to the
        // lowest FLOOR (a Hann window leaks to -84 dB some 11 bins away).
        const double t = 2.0 * std::numbers::pi * static_cast<double>(i) / static_cast<double>(size_);
        window_[i] = 0.35875 - 0.48829 * std::cos(t) + 0.14128 * std::cos(2.0 * t) - 0.01168 * std::cos(3.0 * t);
        window_sum_ += window_[i];
    }
}

void Spectrum::analyse(std::span<const float> frames) {
    const std::size_t n = std::min(frames.size(), size_);
    const std::size_t pad = size_ - n;
    const float* src = frames.data() + (frames.size() - n);
    for (std::size_t i = 0; i < size_; ++i) {
        const double x = i < pad ? 0.0 : static_cast<double>(src[i - pad]);
        buf_[i] = {x * window_[i], 0.0};
    }
    fft(buf_);
    // A sine of amplitude A peaks at |X| = A * sum(w) / 2.
    const double scale = 2.0 / window_sum_;
    for (std::size_t k = 0; k <= size_ / 2; ++k) {
        const double mag = std::abs(buf_[k]) * (k == 0 || k == size_ / 2 ? 0.5 : 1.0) * scale;
        db_[k] = static_cast<float>(20.0 * std::log10(std::max(mag, 1e-10)));
    }
}

Spectrum::Peak Spectrum::peak(double rate, double lo_hz, double hi_hz) const {
    const double per_bin = rate / static_cast<double>(size_);
    const auto lo = std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(lo_hz / per_bin)));
    const auto hi = std::min(size_ / 2 - 1, static_cast<std::size_t>(hi_hz / per_bin));
    Peak p;
    std::size_t best = 0;
    for (std::size_t k = lo; k <= hi; ++k) {
        if (db_[k] > p.db) {
            p.db = db_[k];
            best = k;
        }
    }
    if (best == 0) {
        return p;
    }
    const double a = db_[best - 1];
    const double b = db_[best];
    const double c = db_[best + 1];
    const double den = a - 2.0 * b + c;
    const double off = den < 0.0 ? std::clamp(0.5 * (a - c) / den, -0.5, 0.5) : 0.0;
    p.hz = (static_cast<double>(best) + off) * per_bin;
    p.db = static_cast<float>(b - 0.25 * (a - c) * off);
    return p;
}

void Spectrum::columns(double rate, double lo_hz, double hi_hz, bool log_axis, std::span<float> out) const {
    const double bins_per_hz = static_cast<double>(size_) / rate;
    const double last = static_cast<double>(size_ / 2);
    const std::size_t n = out.size();
    const auto cols = static_cast<double>(n);
    for (std::size_t i = 0; i < n; ++i) {
        const double b0 =
            std::clamp(axis_hz(static_cast<double>(i) / cols, lo_hz, hi_hz, log_axis) * bins_per_hz, 0.0, last);
        const double b1 =
            std::clamp(axis_hz(static_cast<double>(i + 1) / cols, lo_hz, hi_hz, log_axis) * bins_per_hz, 0.0, last);
        const auto k0 = static_cast<std::size_t>(std::ceil(b0));
        const auto k1 = static_cast<std::size_t>(std::floor(b1));
        if (k0 <= k1) {
            out[i] = *std::max_element(db_.begin() + static_cast<long>(k0), db_.begin() + static_cast<long>(k1) + 1);
        } else {
            const double mid = 0.5 * (b0 + b1);
            const auto k = std::min(static_cast<std::size_t>(mid), size_ / 2 - 1);
            const double f = mid - static_cast<double>(k);
            out[i] = static_cast<float>(db_[k] * (1.0 - f) + db_[k + 1] * f);
        }
    }
}

} // namespace phos::dsp
