#pragma once

// examplegen's helpers, shared by the song files (examplegen.cpp, grand_piano.cpp).

#include <cstdint>
#include <initializer_list>
#include <string>
#include <utility>

#include "model/workspace.h"

namespace examplegen {

inline constexpr std::uint32_t kRate = 32000; // the SNES rate: good enough, half the size of 48 kHz files

// An instrument from the library, by name (what the projects do, like IMPORT).
phos::model::Instrument take(const std::string& name);
// A melody: (note, beats) in sequence from `start`; note -1 = rest.
void melody(phos::model::Pattern& p, int track, double start, std::initializer_list<std::pair<int, double>> notes,
            int vel = 100);
// An empty pattern of `count` 4/4 bars in sixteenths.
phos::model::Pattern bars(const char* name, int count);
// Track `t` plays instrument `t`, loaded from the library and named after its role in the song.
void track(phos::model::Song& s, int t, const char* name, phos::model::Document& d, const std::string& library_name);

phos::model::Document grand_piano(); // grand_piano.cpp

} // namespace examplegen
