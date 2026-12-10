#pragma once

// Page 5 field tables: one value of the current instrument per field (PLAN.md §7.3). SYNTH's table
// lives in page_synth.cpp; EPIANO and PIANO (M12) are here.

#include <array>
#include <span>
#include <string_view>

#include "model/instrument.h"

namespace phos::ui {

struct SynthField {
    std::string_view label;
    int col;
    int row;
    float (*get)(const model::Instrument&);
    void (*set)(model::Instrument&, float);
    float lo, hi, step;
    const char* format;
    std::span<const std::string_view> labels;
};

inline constexpr std::array<std::string_view, 2> kOffOn = {"OFF", "ON"};
inline constexpr std::array<std::string_view, 3> kEpianoModels = {"TINE", "REED", "FM"};

// clang-format off
inline const std::array<SynthField, 10> kEpianoFields = {{
    {"MODEL", 1, 4, [](const model::Instrument& i) { return static_cast<float>(i.epiano.model); }, [](model::Instrument& i, float v) { i.epiano.model = static_cast<model::EpianoModel>(v); }, 0, 2, 1, nullptr, kEpianoModels},
    {"HARDNESS %", 1, 6, [](const model::Instrument& i) { return i.epiano.hardness * 100.0f; }, [](model::Instrument& i, float v) { i.epiano.hardness = v / 100.0f; }, 0, 100, 5, "%5.0f", {}},
    {"BELL %", 1, 7, [](const model::Instrument& i) { return i.epiano.bell * 100.0f; }, [](model::Instrument& i, float v) { i.epiano.bell = v / 100.0f; }, 0, 100, 5, "%5.0f", {}},
    {"DECAY X", 1, 8, [](const model::Instrument& i) { return i.epiano.decay; }, [](model::Instrument& i, float v) { i.epiano.decay = v; }, 0.25f, 4, 0.05f, "%5.2f", {}},
    {"PICKUP %", 1, 10, [](const model::Instrument& i) { return i.epiano.pickup * 100.0f; }, [](model::Instrument& i, float v) { i.epiano.pickup = v / 100.0f; }, 0, 100, 5, "%5.0f", {}},
    {"DRIVE %", 1, 11, [](const model::Instrument& i) { return i.epiano.drive * 100.0f; }, [](model::Instrument& i, float v) { i.epiano.drive = v / 100.0f; }, 0, 100, 5, "%5.0f", {}},
    {"DAMPER MS", 1, 13, [](const model::Instrument& i) { return i.epiano.damper_ms; }, [](model::Instrument& i, float v) { i.epiano.damper_ms = v; }, 20, 2000, 10, "%5.0f", {}},
    {"THUMP %", 1, 14, [](const model::Instrument& i) { return i.epiano.noise * 100.0f; }, [](model::Instrument& i, float v) { i.epiano.noise = v / 100.0f; }, 0, 100, 5, "%5.0f", {}},
    {"FM RATIO", 33, 4, [](const model::Instrument& i) { return i.epiano.fm_ratio; }, [](model::Instrument& i, float v) { i.epiano.fm_ratio = v; }, 0.5f, 20, 0.5f, "%5.1f", {}},
    {"FM INDEX", 33, 5, [](const model::Instrument& i) { return i.epiano.fm_index; }, [](model::Instrument& i, float v) { i.epiano.fm_index = v; }, 0, 10, 0.1f, "%5.1f", {}},
}};

inline const std::array<SynthField, 10> kPianoFields = {{
    {"HARDNESS %", 1, 4, [](const model::Instrument& i) { return i.piano.hardness * 100.0f; }, [](model::Instrument& i, float v) { i.piano.hardness = v / 100.0f; }, 0, 100, 5, "%5.0f", {}},
    {"UNISON CT", 1, 6, [](const model::Instrument& i) { return i.piano.unison_cents; }, [](model::Instrument& i, float v) { i.piano.unison_cents = v; }, 0, 5, 0.1f, "%5.1f", {}},
    {"INHARM X", 1, 7, [](const model::Instrument& i) { return i.piano.inharm; }, [](model::Instrument& i, float v) { i.piano.inharm = v; }, 0, 2, 0.05f, "%5.2f", {}},
    {"STRETCH", 1, 8, [](const model::Instrument& i) { return i.piano.stretch ? 1.0f : 0.0f; }, [](model::Instrument& i, float v) { i.piano.stretch = v > 0.5f; }, 0, 1, 1, nullptr, kOffOn},
    {"DECAY X", 1, 10, [](const model::Instrument& i) { return i.piano.decay; }, [](model::Instrument& i, float v) { i.piano.decay = v; }, 0.25f, 4, 0.05f, "%5.2f", {}},
    {"DAMPER MS", 1, 11, [](const model::Instrument& i) { return i.piano.damper_ms; }, [](model::Instrument& i, float v) { i.piano.damper_ms = v; }, 20, 2000, 10, "%5.0f", {}},
    {"BRIGHT %", 1, 12, [](const model::Instrument& i) { return i.piano.bright * 100.0f; }, [](model::Instrument& i, float v) { i.piano.bright = v / 100.0f; }, 0, 100, 5, "%5.0f", {}},
    {"BODY %", 33, 4, [](const model::Instrument& i) { return i.piano.body * 100.0f; }, [](model::Instrument& i, float v) { i.piano.body = v / 100.0f; }, 0, 100, 5, "%5.0f", {}},
    {"RESONANCE %", 33, 5, [](const model::Instrument& i) { return i.piano.resonance * 100.0f; }, [](model::Instrument& i, float v) { i.piano.resonance = v / 100.0f; }, 0, 100, 5, "%5.0f", {}},
    {"KEY NOISE %", 33, 6, [](const model::Instrument& i) { return i.piano.key_noise * 100.0f; }, [](model::Instrument& i, float v) { i.piano.key_noise = v / 100.0f; }, 0, 100, 5, "%5.0f", {}},
}};
// clang-format on

} // namespace phos::ui
