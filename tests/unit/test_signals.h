#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

// Test signals and measurements shared by test_vapor.cpp and test_fx.cpp.
namespace phos::test {

inline constexpr std::uint32_t kRate = 48000;
inline constexpr double kPi = 3.14159265358979323846;

inline std::vector<float> sine(double hz, std::size_t frames, float amp = 0.5f) {
    std::vector<float> v(frames);
    for (std::size_t i = 0; i < frames; ++i) {
        v[i] = amp * static_cast<float>(std::sin(2.0 * kPi * hz * static_cast<double>(i) / kRate));
    }
    return v;
}

// Frequency from rising zero crossings in [from, to).
inline double zero_cross_hz(const std::vector<float>& v, std::size_t from, std::size_t to) {
    double first = -1.0;
    double last = -1.0;
    int n = 0;
    for (std::size_t i = from + 1; i < to; ++i) {
        if (v[i - 1] < 0.0f && v[i] >= 0.0f) {
            const double x = static_cast<double>(i - 1) + v[i - 1] / (v[i - 1] - v[i]);
            if (first < 0.0) {
                first = x;
            } else {
                ++n;
            }
            last = x;
        }
    }
    return n > 0 ? n * kRate / (last - first) : 0.0;
}

inline double rms(const std::vector<float>& v, std::size_t from, std::size_t to) {
    double e = 0.0;
    for (std::size_t i = from; i < to; ++i) {
        e += static_cast<double>(v[i]) * v[i];
    }
    return std::sqrt(e / static_cast<double>(std::max<std::size_t>(1, to - from)));
}

} // namespace phos::test
