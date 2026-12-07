#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

#include "dsp/spectrum.h"

using namespace phos;
using Catch::Approx;

namespace {

constexpr double kRate = 48000.0;

std::vector<float> sines(std::initializer_list<std::pair<double, double>> parts, std::size_t n) {
    std::vector<float> v(n, 0.0f);
    for (const auto& [hz, db] : parts) {
        const double a = std::pow(10.0, db / 20.0);
        for (std::size_t i = 0; i < n; ++i) {
            v[i] += static_cast<float>(a * std::sin(2.0 * std::numbers::pi * hz * static_cast<double>(i) / kRate));
        }
    }
    return v;
}

} // namespace

TEST_CASE("spectrum reads a sine at its frequency and level in dBFS", "[dsp][spectrum]") {
    dsp::Spectrum s(4096);
    // Full scale at a bin centre (1500 Hz = bin 128) and between two bins (1000 Hz = bin 85.3).
    for (const double hz : {1500.0, 1000.0, 437.0}) {
        s.analyse(sines({{hz, 0.0}}, 8192));
        const auto p = s.peak(kRate, 20.0, 20000.0);
        CHECK(p.hz == Approx(hz).margin(1.0));
        CHECK(p.db == Approx(0.0).margin(0.5)); // scalloping corrected by the interpolation
    }
    s.analyse(sines({{440.0, -20.0}}, 4096));
    const auto p = s.peak(kRate, 20.0, 20000.0);
    CHECK(p.hz == Approx(440.0).margin(1.0));
    CHECK(p.db == Approx(-20.0).margin(0.5));

    s.analyse(std::vector<float>(4096, 0.0f));
    CHECK(*std::max_element(s.db().begin(), s.db().end()) < -150.0f);
}

TEST_CASE("spectrum columns follow a log or linear frequency axis", "[dsp][spectrum]") {
    CHECK(dsp::axis_hz(0.0, 20.0, 20000.0, true) == Approx(20.0));
    CHECK(dsp::axis_hz(1.0, 20.0, 20000.0, true) == Approx(20000.0));
    CHECK(dsp::axis_hz(0.5, 20.0, 20000.0, true) == Approx(632.456).margin(0.01)); // geometric mean
    CHECK(dsp::axis_hz(0.5, 0.0, 20000.0, false) == Approx(10000.0));
    for (const double t : {0.1, 0.37, 0.9}) {
        CHECK(dsp::axis_pos(dsp::axis_hz(t, 20.0, 20000.0, true), 20.0, 20000.0, true) == Approx(t));
    }

    // 100 Hz at -6 dB and 5 kHz at -30 dB on 400 log columns: each shows at its column, quiet between.
    dsp::Spectrum s(4096);
    s.analyse(sines({{100.0, -6.0}, {5000.0, -30.0}}, 4096));
    std::vector<float> col(400);
    s.columns(kRate, 20.0, 20000.0, true, col);
    auto at = [&](double hz) {
        const auto i = static_cast<std::size_t>(dsp::axis_pos(hz, 20.0, 20000.0, true) * 400.0);
        return *std::max_element(col.begin() + static_cast<long>(i) - 2, col.begin() + static_cast<long>(i) + 3);
    };
    CHECK(at(100.0) == Approx(-6.0).margin(1.5));
    CHECK(at(5000.0) == Approx(-30.0).margin(1.5));
    CHECK(at(1000.0) < -70.0f);
}
