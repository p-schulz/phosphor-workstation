# PHOSPHOR examples

Everything here is made by `tools/examplegen/examplegen.cpp` from PHOSPHOR's own synths, chips and
offline renderer; there is no third-party audio. Rebuild it with:

    cmake --build --preset mac-debug --target examples

## library/ — an instrument library (47 `.phinst` bundles)

| Group | Instruments |
|---|---|
| Game Boy | GB PULSE 12 / 25 / 50 / 75 (fixed duty), GB LEAD (volume + duty macros, vibrato), GB ARP (major-chord arp macro), GB WAVE TRI / SAW / ORGAN (4-bit wave RAM), GB NOISE KICK / SNARE / HAT |
| SNES | SNES STRINGS, BRASS, FLUTE, BASS (looped BRR), SNES HARP, KICK, SNARE, HAT (one-shot BRR): synth patches rendered at 32 kHz, DC removed, normalised, BRR-encoded |
| Vaporwave | E.PIANO, VAPOR PAD, SYNTH BASS, DRUM KIT, GLASS BELL |
| Modelled keys | TINE, TINE BARK, REED, FM KEYS (EPIANO: tine and reed pianos, FM keys); GRAND, GRAND SOFT, UPRIGHT (PIANO: waveguide strings, felt hammers, soundboard, sympathetic resonance with the pedal) |
| Shapes | SHAPE SINE, TRIANGLE, SAW, SQUARE, PULSE 25, PULSE 10, SUPERSAW, NOISE, WAVETABLE, SNES SAW (levels matched by RMS) |
| GM names | PIANO (the GRAND), BASS, STRINGS, SYNTH LEAD, DRUMS: picked up by `IMPORT song.mid` (see below) |

Use them: copy the bundles into your library folder (`~/Documents/PHOSPHOR/Instruments/`, the
folder `LIBRARY` opens on Page 2), select an instrument slot with `INST <n>` and type
`IMPORT GB ARP` (or press ENTER on it in Page 2). `EXPORT INST [name]` adds your own sounds.

## projects/ — six songs built from that library

Each project was assembled by loading instruments from `library/` (as `IMPORT` does) and naming
them after their role. `LOAD <path to the .phosphor>`, then Space.

| Project | What it shows |
|---|---|
| GB ADVENTURE | 140 BPM chiptune in A minor: intro (arpeggio macro), verse (pulse 25 % lead with delayed vibrato), chorus (lead + 12.5 % harmony), bridge; wave-channel bass, noise drums. SONG mode, order A B C B C D C. |
| SNES FIELD | 96 BPM RPG field theme in D: BRR strings, flute, brass, harp, bass and drums, S-DSP echo with the low-pass FIR, STRICT SNES (8 voices). |
| VAPOR PLAZA | 72 BPM: a 96 BPM e-piano / bass source (section D) resampled into two loop slots: VARISPEED (intro, outro) and SLICE (the groove, ducked by the kick); pad and bell on the plate, tape and chorus, VAPOR 50. |
| GATED DRUMS | 96 BPM: the same two bars of drums (big snare on 2 and 4, a tom fill) four times: dry, then through each mode of the GATE effect, the 1980s gated reverb: GATED (a room cut by a gate keyed from the drums), NONLIN (a flat burst that stops dead), REVERSE (a swelling burst). Each version has its own drum track with the effect as insert 1; bass and pad underneath. |
| WAVEFORMS | 16 shapes, one per track and section, each playing the same two bars (arpeggio, held note) at the same loudness: sine, triangle, saw, square, pulse 25 % / 10 %, supersaw, noise, Game Boy pulse 12.5 / 25 / 50 %, Game Boy 4-bit triangle / saw / organ waves, a morphing wavetable and a SNES BRR saw. Play the song to hear them in turn, or pick a section with `SECTION <A-P>`. |
| GRAND PIANO | The modelled PIANO, one short piece per feature. A NOCTURNE (66 BPM, E minor): arpeggios and melody with the pedal changed on every bar (track 1's CC 64 lane, `PR AUTO 64`). B DYNAMICS: one chord eight times from pp to ff, the hammer felt hardening. C PEDAL: a staccato chord with the pedal up (dry; only the damperless top keys ring), then with it down (it rings on and the other strings answer: RESONANCE) until the dampers fall. D REPEAT: repeated notes and a trill, each key struck again in its own voice. E UPRIGHT: a stride tune on the UPRIGHT. F CHORALE: GRAND SOFT under the pedal, left to ring. |
| ELECTRIC PIANO | The modelled EPIANO, one short piece per preset. A SUITCASE (76 BPM, D major): ninth chords and a melody on the TINE, held on the pedal, through TREMOLO at PHASE 180 (the stereo auto-pan). B BARK: the same E minor stab on TINE BARK, louder each bar, from a clean bell to the growl of the tine overdriving its pickup, then a lick at ff. C REED: a soul shuffle on the REED through a plain TREMOLO (PHASE 0). D FM KEYS: a slow ballad through CHORUS, on the pedal. |

## midi/ — GB ADVENTURE.mid

The GB song as a Standard MIDI file with General MIDI programs (square / saw lead, synth bass) and
drums on channel 10. With the library in place, `NEW` and `IMPORT <path>/GB ADVENTURE.mid` builds a
playable project: every track gets SYNTH LEAD, BASS or DRUMS from the library (by GM family), or a
built-in preset when the library has none.
