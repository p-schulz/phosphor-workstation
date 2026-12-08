// GRAND PIANO: the modelled PIANO (M12), one section per thing it does. Every section is a short
// original piece; the CC 64 lanes are the sustain pedal.
//   A NOCTURNE   E minor, 66 BPM: arpeggios under a melody, the pedal changed on each bar (legato
//                pedalling: up on the downbeat, down a sixteenth later), so the strings ring together
//   B DYNAMICS   the same chord eight times from pp to ff: the felt gets harder, the tone brighter
//   C PEDAL      a staccato chord with the pedal up (dry, only the damperless top keys ring), then
//                with the pedal down: the chord rings on and the other strings sound along
//                (resonance), until the dampers fall on beat 3 of the last bar
//   D REPEAT     fast repeated notes and a trill: a key still sounding is struck again in its voice
//   E UPRIGHT    a stride tune on the UPRIGHT: shorter strings, wide unisons, a short sustain
//   F CHORALE    GRAND SOFT, slow chords under the pedal, left to ring out

#include <array>
#include <vector>

#include "examplegen.h"

#include "content/presets.h"

using namespace phos::model;
using phos::content::presets::chord;
using phos::content::presets::note;

namespace examplegen {

namespace {

// The pedal on `track`: down (127) or up (0) from `beat` on.
void pedal(Pattern& p, int track, double beat, bool down) {
    AutomationLane& lane = p.lane_for(track, kCcSustain);
    const auto step = static_cast<std::size_t>(beat * 4.0 + 0.5);
    if (step < lane.values.size()) {
        lane.values[step] = static_cast<std::int16_t>(down ? 127 : 0);
    }
}

// Legato pedalling: up on each bar's downbeat, down again a sixteenth later.
void pedal_bars(Pattern& p, int track, int count) {
    for (int bar = 0; bar < count; ++bar) {
        pedal(p, track, bar * 4.0, false);
        pedal(p, track, bar * 4.0 + 0.25, true);
    }
}

// Eight eighths of a broken chord.
void arpeggio(Pattern& p, int track, double beat, const std::array<int, 8>& notes, int vel) {
    for (std::size_t k = 0; k < notes.size(); ++k) {
        note(p, track, beat + 0.5 * static_cast<double>(k), 0.5, notes[k], vel - (k % 2 ? 8 : 0));
    }
}

Pattern nocturne() {
    Pattern p = bars("NOCTURNE", 8);
    const std::array<int, 8> em = {40, 47, 52, 55, 59, 55, 52, 47};
    const std::array<int, 8> c = {36, 43, 48, 52, 55, 52, 48, 43};
    const std::array<int, 8> am = {45, 52, 57, 60, 64, 60, 57, 52};
    const std::array<int, 8> b7 = {35, 42, 47, 51, 57, 51, 47, 42};
    const std::array<const std::array<int, 8>*, 6> left = {&em, &c, &am, &b7, &em, &c};
    for (std::size_t bar = 0; bar < left.size(); ++bar) {
        arpeggio(p, 0, 4.0 * static_cast<double>(bar), *left[bar], 58);
    }
    melody(p, 0, 24, {{45, 0.5}, {52, 0.5}, {57, 0.5}, {60, 0.5}, {35, 0.5}, {42, 0.5}, {47, 0.5}, {51, 0.5}}, 56);
    chord(p, 0, 28, 3.5, {28, 40, 47}, 62);                    // the low strings: two-stage decay, stretched partials
    melody(p, 0, 0, {{71, 2},   {72, 0.5}, {71, 0.5}, {67, 1}, // Em
                     {64, 1.5}, {67, 0.5}, {72, 2},            // C
                     {76, 1.5}, {74, 0.5}, {72, 1},   {71, 1}, // Am
                     {69, 1},   {71, 1},   {75, 2},            // B7
                     {76, 2},   {79, 0.5}, {78, 0.5}, {76, 1}, // Em
                     {72, 1.5}, {76, 0.5}, {79, 2},            // C
                     {81, 1},   {79, 1},   {78, 1},   {75, 1}, // Am B7
                     {76, 3.5}},                               // Em
           84);
    note(p, 0, 28.5, 3.0, 64, 60);
    note(p, 0, 29.0, 2.5, 67, 58);
    pedal_bars(p, 0, 8);
    return p;
}

Pattern dynamics() {
    Pattern p = bars("DYNAMICS", 4);
    const std::array<int, 8> vel = {16, 30, 45, 60, 75, 90, 108, 127};
    for (std::size_t k = 0; k < vel.size(); ++k) {
        chord(p, 0, 2.0 * static_cast<double>(k), 1.75, {36, 48, 55, 64, 72}, vel[k]);
    }
    return p;
}

Pattern pedal_demo() {
    Pattern p = bars("PEDAL", 4);
    // Bar 1: pedal up. A short ff chord: the dampers stop it at once, but the top keys (no dampers)
    // ring on.
    pedal(p, 0, 0, false);
    chord(p, 0, 0, 0.25, {36, 43, 48, 55, 64}, 115);
    chord(p, 0, 2, 0.25, {96, 100, 103}, 90);
    // Bar 3: pedal down first, the same chord: it rings, and the open strings answer it.
    pedal(p, 0, 7.75, true);
    chord(p, 0, 8, 0.25, {36, 43, 48, 55, 64}, 115);
    chord(p, 0, 10, 0.25, {96, 100, 103}, 90);
    pedal(p, 0, 14, false); // the dampers fall
    return p;
}

Pattern repeat() {
    Pattern p = bars("REPEAT", 2);
    for (int k = 0; k < 16; ++k) { // A4 in sixteenths, crescendo: one voice, struck again and again
        note(p, 0, 0.25 * k, 0.25, 69, 40 + 5 * k);
    }
    for (int k = 0; k < 16; ++k) { // a trill over a held bass octave
        note(p, 0, 4.0 + 0.25 * k, 0.25, k % 2 ? 78 : 76, 70 + (k % 2 ? 0 : 10));
    }
    chord(p, 0, 4, 4, {40, 52}, 80);
    return p;
}

Pattern upright() {
    Pattern p = bars("UPRIGHT", 4);
    const std::array<int, 4> roots = {36, 33, 38, 43}; // C Am Dm G7
    const std::array<std::array<int, 3>, 4> chords = {{{52, 55, 60}, {52, 57, 60}, {53, 57, 62}, {53, 59, 62}}};
    for (std::size_t bar = 0; bar < 4; ++bar) {
        const double b = 4.0 * static_cast<double>(bar);
        note(p, 2, b, 0.8, roots[bar], 92);
        note(p, 2, b + 2, 0.8, roots[bar] + (bar == 3 ? -5 : 7), 86);
        for (const double off : {1.0, 3.0}) {
            for (const int n : chords[bar]) {
                note(p, 2, b + off, 0.6, n, 74);
            }
        }
    }
    melody(p, 2, 0, {{72, 0.5},  {76, 0.5},  {79, 0.75}, {76, 0.25}, {81, 1},   {79, 1},   {76, 0.5},  {72, 0.5},
                     {69, 0.75}, {72, 0.25}, {76, 1},    {-1, 1},    {74, 0.5}, {77, 0.5}, {81, 0.75}, {77, 0.25},
                     {74, 1},    {72, 1},    {71, 0.5},  {74, 0.5},  {77, 0.5}, {79, 0.5}, {83, 2}},
           96);
    return p;
}

Pattern chorale() {
    Pattern p = bars("CHORALE", 4);
    chord(p, 1, 0, 4, {36, 48, 55, 64, 72}, 52);  // C
    chord(p, 1, 4, 4, {33, 45, 52, 60, 69}, 48);  // Am
    chord(p, 1, 8, 4, {29, 41, 57, 65, 72}, 50);  // F
    chord(p, 1, 12, 4, {24, 36, 55, 64, 76}, 44); // C, low and wide: let it ring
    pedal_bars(p, 1, 4);
    return p;
}

} // namespace

Document grand_piano() {
    Document d;
    Song& s = d.song;
    track(s, 0, "GRAND", d, "GRAND");
    track(s, 1, "SOFT", d, "GRAND SOFT");
    track(s, 2, "UPRIGHT", d, "UPRIGHT");
    s.patterns = {nocturne(), dynamics(), pedal_demo(), repeat(), upright(), chorale()};
    const std::array<int, 6> bpm10 = {660, 900, 720, 1000, 1320, 600};
    for (std::size_t k = 0; k < bpm10.size(); ++k) {
        s.sections[k] = Section{static_cast<int>(k), 1, bpm10[k], 4, 4};
    }
    s.order = {0, 1, 2, 3, 4, 5};
    s.play_mode = PlayMode::Song;
    s.metronome = MetronomeMode::Off;
    s.tracks[0].send_a = 0.15f; // a little room
    s.tracks[1].send_a = 0.25f;
    s.tracks[2].send_a = 0.1f;
    s.tracks[2].volume_db = -2.0f;
    s.master_db = -5.0f; // headroom: the ff chords of DYNAMICS stay below the limiter
    return d;
}

} // namespace examplegen
