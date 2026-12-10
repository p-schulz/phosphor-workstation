# M10 checklist — LV2 on the uConsole

For the M10 AC on the device (PLAN.md §9 M10, P4): an LV2 instrument and an LV2 effect load, play, save
with the project and reload identically; a render equals the live sound; PHOSPHOR's own audio code stays
allocation-free. Done on the uConsole (CM4, Debian bookworm, aarch64) from the USB-stick archive
(`tools/pack-offline.sh`, which bundles lilv and the LV2 headers in `deps/`).

Plugin names below are examples from the test packages; `PLUGIN` and `FX … PLUGIN` take any unique
part of a name as the scan lists it.

| # | Check | How | OK | Notes |
|---|---|---|---|---|
| 1 | The build has LV2 hosting and all tests pass (they include PHOSPHOR's own LV2 test bundles: gain, sine with worker and state, a crashing and a hanging one) | `tools/setup-linux.sh release --lv2-plugins`; it ends with "LV2 hosting: on" and "All tests passed" | [ ] | |
| 2 | The test plugins are installed | the script lists x42-plugins, dragonfly-reverb-lv2, mda-lv2, setbfree, lsp-plugins-lv2 (or "skipped") | [ ] | |
| 3 | The scan finds the LV2 bundles; none crash it, hanging ones are flagged | `build/linux-release/phosphor --scan-plugins` (takes a while for LSP) | [ ] | send the output |
| 4 | An LV2 instrument plays a note: level, CPU, no own allocations | `phosphor --probe-plugin "EPiano"` (MDA), then `"setBfree"` | [ ] | send the output |
| 5 | An LV2 effect processes | `phosphor --probe-plugin "Dragonfly Plate"` (or an x42 EQ) | [ ] | send the output |
| 6 | Page X shows the plugins; the instrument plays from the keyboard (KEYJAZZ or USB) | `INST 1`, `PLUGIN EPiano`, `PX`, play | [ ] | |
| 7 | An LV2 effect on a track insert works and its parameters change the sound | `FX 1 PLUGIN Dragonfly Plate`, Page X parameters with ▲ / ▼ and + / − | [ ] | |
| 8 | A MIDI-learned controller moves an LV2 parameter | Page X, focus a parameter, `L`, turn a knob | [ ] | |
| 9 | Save → quit → load: the same plugins with the same parameter values, same sound | change a few parameters, `SAVE LV2TEST`, quit, start, `LOAD LV2TEST` | [ ] | |
| 10 | `RENDER` sounds like playback (the render makes its own plugin instances) | a pattern on the plugin track, `RENDER`, play the WAV next to live playback | [ ] | |
| 11 | No xruns at 512 frames on the headphone jack with the plugin track playing; CPU on Page S | `AUDIO BUFFER 512`, PLAY for a few minutes | [ ] | CPU % |
| 12 | Quitting with plugins loaded does not hang or crash (the LSP file-based plugins are never `cleanup()`-ed on purpose) | load an LSP sampler or reverb, quit | [ ] | |

Signed off: ______  Date: ______
