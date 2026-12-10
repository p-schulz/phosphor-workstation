// ELECTRIC PIANO: the modelled EPIANO (M12), one section per preset. Every section is a short
// original piece.
//   A SUITCASE   TINE, D major, 76 BPM: ninth chords under a melody, the pedal held over each bar,
//                through TREMOLO at PHASE 180 (the stereo auto-pan of the suitcase pianos)
//   B BARK       TINE BARK, 98 BPM: the same E minor stab four times louder, from a clean bell to
//                the growl of a tine swinging past the pickup's knee, then a lick at ff
//   C REED       REED, 104 BPM: a soul shuffle, bass in the left hand, chords on the offbeats,
//                through TREMOLO at PHASE 0 (the plain tremolo of the reed pianos' amplifiers)
//   D FM KEYS    FM KEYS, 80 BPM: a slow ballad through CHORUS, held on the pedal

#include <array>

#include "examplegen.h"

#include "content/presets.h"

using namespace phos::model;
using phos::content::presets::chord;
using phos::content::presets::note;

namespace examplegen {

namespace {

// Left-hand root for a bar and a right-hand voicing on beats 1 and 2+.
void comp(Pattern& p, int track, double beat, int root, std::initializer_list<int> voicing, int vel) {
    note(p, track, beat, 3.75, root, vel + 6);
    chord(p, track, beat, 2.0, voicing, vel);
    chord(p, track, beat + 2.5, 1.5, voicing, vel - 8);
}

Pattern suitcase() {
    Pattern p = bars("SUITCASE", 8);
    comp(p, 0, 0, 38, {54, 57, 61, 64}, 62);  // Dmaj9
    comp(p, 0, 4, 35, {50, 54, 57, 61}, 60);  // Bm9
    comp(p, 0, 8, 31, {54, 57, 59, 62}, 60);  // Gmaj9
    comp(p, 0, 12, 33, {55, 59, 62, 66}, 58); // A13sus
    comp(p, 0, 16, 38, {54, 57, 61, 64}, 64);
    comp(p, 0, 20, 35, {50, 54, 57, 61}, 62);
    comp(p, 0, 24, 31, {54, 57, 59, 62}, 62);
    chord(p, 0, 28, 4, {33, 55, 59, 62, 66}, 56);
    melody(p, 0, 0, {{78, 1.5}, {76, 0.5}, {73, 2},            // Dmaj9
                     {74, 1},   {73, 0.5}, {71, 0.5}, {69, 2}, // Bm9
                     {71, 1.5}, {74, 0.5}, {78, 1},   {76, 1}, // Gmaj9
                     {76, 3},   {-1, 1},                       // A13sus
                     {78, 1.5}, {81, 0.5}, {83, 2},            // Dmaj9
                     {81, 1},   {78, 0.5}, {76, 0.5}, {74, 2}, // Bm9
                     {74, 1},   {76, 1},   {78, 1},   {81, 1}, // Gmaj9
                     {73, 4}},                                 // A13sus
           80);
    pedal_bars(p, 0, 8);
    return p;
}

Pattern bark() {
    Pattern p = bars("BARK", 4);
    const std::array<int, 3> vel = {40, 72, 100};
    for (std::size_t bar = 0; bar < vel.size(); ++bar) {
        const double b = 4.0 * static_cast<double>(bar);
        note(p, 1, b, 0.5, 40, vel[bar]);
        note(p, 1, b + 2, 0.5, 40, vel[bar]);
        for (const double off : {0.0, 0.75, 1.5, 2.5, 3.0}) {
            chord(p, 1, b + off, 0.25, {50, 55, 59, 62}, vel[bar]); // Em7
        }
    }
    melody(p, 1, 12, {{79, 0.25}, {76, 0.25}, {74, 0.25}, {71, 0.25}, {74, 0.5}, {76, 0.25}, {79, 0.75}, {-1, 0.25}},
           124);
    chord(p, 1, 15, 1, {40, 50, 55, 59, 62}, 127);
    return p;
}

Pattern reed() {
    Pattern p = bars("REED", 4);
    const std::array<int, 4> roots = {36, 36, 41, 36}; // C7 C7 F7 C7
    for (std::size_t bar = 0; bar < roots.size(); ++bar) {
        const double b = 4.0 * static_cast<double>(bar);
        const int r = roots[bar];
        melody(p, 2, b, {{r, 0.75}, {-1, 0.75}, {r + 7, 0.5}, {r + 10, 0.75}, {-1, 0.75}, {r + 7, 0.5}}, 88);
        for (const double off : {0.5, 1.5, 2.5, 3.5}) {
            if (r == 36) {
                chord(p, 2, b + off, 0.4, {58, 64, 67}, off == 0.5 ? 84 : 74); // C7: Bb E G
            } else {
                chord(p, 2, b + off, 0.4, {57, 63, 65}, off == 0.5 ? 84 : 74); // F7: A Eb F
            }
        }
    }
    return p;
}

Pattern fm_ballad() {
    Pattern p = bars("FM KEYS", 4);
    chord(p, 3, 0, 4, {41, 53, 57, 60, 64}, 70);  // Fmaj7
    chord(p, 3, 4, 4, {40, 52, 55, 59, 62}, 66);  // Em7
    chord(p, 3, 8, 4, {38, 50, 57, 60, 65}, 68);  // Dm7
    chord(p, 3, 12, 4, {43, 55, 59, 64, 67}, 62); // Cmaj7 / G
    melody(p, 3, 0, {{76, 2}, {77, 1}, {79, 1}, {74, 3}, {71, 1}, {72, 2}, {74, 1}, {77, 1}, {76, 4}}, 86);
    pedal_bars(p, 3, 4);
    return p;
}

FxSlot fx(FxType type, std::initializer_list<float> values) {
    FxSlot f = make_fx(type);
    std::size_t k = 0;
    for (const float v : values) {
        f.p[k++] = v;
    }
    return f;
}

} // namespace

Document electric_piano_project() {
    Document d;
    Song& s = d.song;
    track(s, 0, "TINE", d, "TINE");
    track(s, 1, "BARK", d, "TINE BARK");
    track(s, 2, "REED", d, "REED");
    track(s, 3, "FM", d, "FM KEYS");
    s.patterns = {suitcase(), bark(), reed(), fm_ballad()};
    const std::array<int, 4> bpm10 = {760, 980, 1040, 800};
    for (std::size_t k = 0; k < bpm10.size(); ++k) {
        s.sections[k] = Section{static_cast<int>(k), 1, bpm10[k], 4, 4};
    }
    s.order = {0, 1, 2, 3};
    s.play_mode = PlayMode::Song;
    s.metronome = MetronomeMode::Off;
    s.tracks[0].inserts[0] = fx(FxType::Tremolo, {4.5f, 0.6f, 180.0f}); // auto-pan
    s.tracks[2].inserts[0] = fx(FxType::Tremolo, {5.5f, 0.35f, 0.0f});  // tremolo
    s.tracks[3].inserts[0] = fx(FxType::Chorus, {0.0f, 1.0f, 8000.0f, 0.0f, 0.5f});
    s.tracks[1].volume_db = -4.0f; // the ff stabs and lick of BARK: below the limiter
    s.tracks[2].volume_db = -2.0f;
    s.tracks[0].send_a = 0.15f;
    s.tracks[3].send_a = 0.25f;
    s.master_db = -4.0f;
    return d;
}

} // namespace examplegen
