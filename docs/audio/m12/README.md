# M12 listening renders

For the owner's sign-off of the seven modelled-keys presets (PLAN.md M12, AC "Listening"). Rendered
offline from the example projects with `phosphor --render-audio <project> --stems`, 48 kHz, stored
as 16-bit FLAC with the silence before and after each stem trimmed. Not packaged with the app.

| File | Preset | What plays |
|---|---|---|
| `grand.flac` | GRAND | GRAND PIANO sections A–D: NOCTURNE (pedalled arpeggios and melody), DYNAMICS (one chord pp → ff), PEDAL (dry, then under the pedal with resonance), REPEAT (restrikes, trill) |
| `grand-soft.flac` | GRAND SOFT | GRAND PIANO F CHORALE: slow chords under the pedal |
| `upright.flac` | UPRIGHT | GRAND PIANO E: a stride tune |
| `tine.flac` | TINE | ELECTRIC PIANO A SUITCASE: ninth chords and melody on the pedal, TREMOLO auto-pan (PHASE 180) |
| `tine-bark.flac` | TINE BARK | ELECTRIC PIANO B BARK: an E minor stab louder each bar, then a lick at ff |
| `reed.flac` | REED | ELECTRIC PIANO C REED: a soul shuffle through TREMOLO (PHASE 0) |
| `fm-keys.flac` | FM KEYS | ELECTRIC PIANO D: a ballad through CHORUS, on the pedal |
| `grand-piano-project.flac` | all three pianos | the whole GRAND PIANO project (mix) |
| `electric-piano-project.flac` | all four e-pianos | the whole ELECTRIC PIANO project (mix) |

Regenerate after a sound change (`build/linux-release/phosphor` or the Mac build), then trim and encode:

    phosphor --render-audio "examples/projects/GRAND PIANO.phosphor" --stems --out /tmp/gp.wav
    phosphor --render-audio "examples/projects/ELECTRIC PIANO.phosphor" --stems --out /tmp/ep.wav
    ffmpeg -i /tmp/gp_1_GRAND.wav -af "silenceremove=start_periods=1:start_threshold=-75dB,areverse,silenceremove=start_periods=1:start_threshold=-75dB,areverse" -sample_fmt s16 grand.flac
