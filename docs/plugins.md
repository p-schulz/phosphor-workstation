# Hosting external plugins (VST3, LV2, Audio Units, CLAP): plan

Status: **decided** (2026-11-30): milestone **M10**, started alongside the open M9 items (ADR 0003).
Architecture in ADR 0002. The owner's decisions are in §10.

## 1. Summary

PHOSPHOR hosts third-party instruments and effects behind a narrow interface that the engine calls like
one of its own effect units. Every plugin gets a PHOSPHOR page of its own parameters, so it works on the
device without a mouse and without a plugin window.

1. **Order: VST3 → LV2 → AU → CLAP** (D1). VST3 first: since VST 3.8 (October 2025) the SDK is MIT
   and it runs on Linux arm64. LV2 second: the common format on Linux and the Pi (Zynthian, x42, LSP).
   Audio Units for macOS third, CLAP last.
2. **Primary target: the uConsole with Debian** (bookworm, aarch64, labwc desktop), developed and tested
   on the Mac as well (D4).
3. **In-process hosting, scanning in a child process** with a block list (D2).
4. **Plugins are instruments and effects like the built-in ones:** instrument kind `PLUGIN`, effect type
   `PLUGIN` in every insert, return and master slot.
5. **Page X, EXTERNAL, is the plugin editor** (D4, D5): every parameter in PHOSPHOR's look, learnable to
   MIDI controllers. The plugins' own windows come later, if at all.
6. **Plugin calls run in a counted *foreign* scope** of the allocation guard (D3); PHOSPHOR's own code
   keeps the full real-time rules.

Rough size: P0–P3 (VST3 with Page X on the uConsole) 4–5 weeks, LV2 2 weeks, AU 1–1.5 weeks, CLAP
1 week, offline render and delay compensation 1 week. Coarse; plugin compatibility testing is the
uncertain part.

## 2. Formats

| Format | License of what PHOSPHOR uses | Platforms | On the uConsole / Pi | Order |
|---|---|---|---|---|
| **VST3** | VST3 SDK 3.8: MIT; the "VST" name only under Steinberg's trademark rules (D7) | macOS, Windows, Linux (x64, arm64) | some arm64 builds (LSP, DSP56300 emulators, …) | 1 |
| **LV2** | lilv, serd, sord, sratom, zix, lv2 headers: ISC | Linux (macOS possible) | the standard: x42, LSP, Calf, Dragonfly, Zynthian's engines | 2 |
| **Audio Unit** (AUv2 API, also loads AUv3) | Apple system frameworks | macOS | – | 3 |
| **CLAP** | MIT (header-only C ABI) | macOS, Windows, Linux | some (Surge XT, u-he, …) | 4 |
| VST2 | SDK no longer distributable | – | – | no |

No hosting framework: JUCE, Tracktion Engine and Carla are GPL or commercial. The hosting code is the
project's own, written against the SDKs and system APIs.

## 3. What a plugin needs from the host

- **Processing:** float buffers of up to 2048 frames, the maximum block size and the sample rate set
  before activation, MIDI events with sample offsets inside a block, parameter changes (VST3:
  sample-accurate queues; LV2: control ports and atom events).
- **Lifetime:** create, set up, activate and destroy on the UI thread; process on the audio thread;
  suspend for a sample rate or buffer change.
- **State:** a blob (VST3 component + controller state, LV2 state extension, AU class info, CLAP state)
  saved with the project.
- **Transport:** tempo, time signature, play state, position (VST3 `ProcessContext`, LV2 `time:Position`,
  AU host callbacks, CLAP transport event).
- **Latency:** read it, show it, compensate it in the mixer (P5).
- **A run loop** for plugins that need timers on Linux (VST3 `IRunLoop`), driven by the UI thread.

## 4. Architecture

### 4.1 Layers

```
phosphor_core (no SDK headers)            phosphor_plugins (new library, app level)
  engine::PluginProcessor  <-- implements --  Vst3Processor, Lv2Processor, AuProcessor, ClapProcessor
  (pure virtual, real-time contract)        PluginHost: scan, create, destroy, state
                                           links: VST3 SDK (MIT), lilv (ISC), AudioToolbox (macOS)
phosphor_ui (no SDK headers)
  Page X uses ui::AppContext (plugin list, parameters, values)
app
  owns PluginHost; implements the AppContext calls; the scan child process (--scan-plugin <path>)
```

`phosphor_core` and `phosphor_ui` keep their rule (no GL or device headers): they see only
`engine::PluginProcessor`, with `process(in, out, frames, events, params, transport)`, `latency()` and
`tail()`. Everything format-specific lives in `phosphor_plugins`, built only with the app.

### 4.2 Threads and lifetimes

- The **UI thread** creates, sets up and destroys instances and reads or writes their state. They are
  owned by a `PluginRack` beside the `SnapshotBuilder`, which already keeps effect units alive across
  snapshots the same way.
- A **snapshot** holds plain pointers to the instances it uses. An instance is destroyed only after
  every snapshot that refers to it has come back through the release queue (PLAN.md §6.3), as the engine
  already retires snapshots while voices still play their samples.
- **Parameter changes** from Page X, MIDI learn and automation travel to the audio thread through a
  preallocated SPSC queue per instance (id, value, sample offset). Changes the plugin makes itself come
  back through a second queue, so Page X shows them and undo records them.
- **Sample rate / buffer changes:** the UI thread sends a "bypass plugins" command, waits for the
  acknowledgement, deactivates, sets up and reactivates the plugins, then lifts the bypass.

### 4.3 Instruments

The instrument kind `PLUGIN` holds the plugin reference and its state. The engine allocates no voices
for it: note-on/off, pitch bend, CCs and the sustain pedal go to the plugin as events with their exact
sample offsets (the engine already places MIDI sample-accurately; for plugins it passes offsets instead
of splitting the block). The output goes into the track bus, so inserts, sends, fader, pan, automation
and the analyser work as for any track. Stereo output first; multi-output plugins later.

### 4.4 Effects

`FxType::Plugin` joins the effect types in every slot: two track inserts, the returns, the two master
inserts. `run_fx()` calls the instance like a built-in `FxUnit`. Side-chain input later.

### 4.5 Real-time rules (D3: approved)

A plugin's `process()` is foreign code: it may allocate, lock or log. The debug allocation guard gets a
*foreign* sub-scope around each plugin call; allocations there are counted per plugin and shown on
Page X ("ALLOCATES ON THE AUDIO THREAD"), but do not abort. Any allocation outside that scope still
aborts: PHOSPHOR's own audio code keeps the full rules. CPU time per plugin is measured and shown.

### 4.6 Latency and offline rendering

- **Latency:** shown per plugin; delay compensation in the mixer (delay the other paths by the largest
  latency on the way to the master) in P5.
- **Offline render** (`RENDER`, `RESAMPLE`, stems): the offline engine gets its own instances, created
  from the saved state and run in offline mode (VST3 `kOffline`, LV2 / CLAP equivalents), so a render
  never disturbs live playback and is repeatable.

### 4.7 Project format

`schemaVersion` 7 with a migration (older projects simply have no plugins):

```json
"instruments": [{ "kind": "PLUGIN", "name": "SURGE", "plugin": {
    "format": "VST3", "id": "<class id or LV2 URI>", "name": "Surge XT", "vendor": "Surge Synth Team",
    "version": "1.3.4", "state": "plugins/03.state" } }]
```

The state is a file in the project bundle. A plugin missing at load becomes a placeholder: silent, its
state kept and saved back untouched, a message names it, and it plays again once installed.

### 4.8 Scanning and crash safety (D2)

- **Scan in a child process:** `phosphor --scan-plugin <path>` loads one plugin, reads its description
  (format, id, name, vendor, kind, inputs / outputs, parameters) and prints JSON; the app collects the
  results into `plugins.json` beside `settings.json`. A plugin that crashes or hangs the child (timeout)
  goes on a block list. Only new or changed files are rescanned (VST3 `moduleinfo.json`, LV2 manifests).
  `PLUGINS RESCAN` triggers it by hand.
- **Folders:** Linux `~/.vst3`, `/usr/lib/vst3`, `/usr/local/lib/vst3`, `LV2_PATH` or `~/.lv2`,
  `/usr/lib/lv2`, `/usr/local/lib/lv2` (Debian also `/usr/lib/aarch64-linux-gnu/lv2`); macOS
  `/Library/Audio/Plug-Ins/{VST3,Components,CLAP}` and the same under `~`; extra folders in settings.
- **In-process:** a crashing plugin ends PHOSPHOR; autosave makes that recoverable. An out-of-process
  bridge stays possible later.

## 5. User interface

### 5.1 Page X, EXTERNAL

- **Browser:** the scanned plugins, filtered by instruments / effects / format, with vendor; ENTER puts
  the selected one into the current instrument, or (from Page M) into the focused effect slot.
- **Parameters:** `NAME = [value]` fields in pages of 16, with the plugin's own value text (VST3
  `getParamStringByValue`, LV2 scale points and units). Every field can be learned with `L` and automated
  like other values: on the uConsole and the device this is how plugins are played.
- **Status line:** format, latency, CPU per block, allocations on the audio thread (debug builds).

### 5.2 Plugin windows (later)

Not in the first version (D4). Later, where a desktop runs: a separate native window holding the
plugin's view (Linux X11 or XWayland under labwc, macOS NSView, Windows HWND); the CRT canvas stays
untouched.

### 5.3 Commands

`PLUGINS` (Page X browser; `SCAN` new and changed modules, `RESCAN` also blocked ones),
`PLUGIN <name>` (into the current instrument), `PLUGIN NEXT|PREV` (the plugin Page X shows),
`PLUGIN PARAM <n|name> <0-100|list entry>`, `FX 1|2|M1|M2|RA|RB PLUGIN <name>`. A name may be any
unique part of the plugin's name. Extra folders: `PHOSPHOR_VST3_PATH` (a settings entry later).

## 6. Per format

**VST3:** load the module (`.vst3` bundle; `dlopen`, `CFBundle` on macOS), `GetPluginFactory`, create the
component and its edit controller (one object, or two connected through `IConnectionPoint`),
`IAudioProcessor::setupProcessing` (max 2048 frames, `kRealtime` / `kOffline`), `setActive`,
`setProcessing`; per block a `ProcessData` with `IEventList` (notes) and `IParameterChanges`;
`IHostApplication` and, on Linux, `IRunLoop` from the host. The SDK's hosting helpers
(`public.sdk/source/vst/hosting`) cover module loading, events and parameter changes. Only the
`base`, `pluginterfaces` and `public.sdk` parts are needed (no VSTGUI).

**LV2:** `lilv` for discovery and instantiation (`lilv_world_load_all`), URID map, audio and control
ports connected to preallocated buffers, an atom sequence port for MIDI and time, state through the
state extension (`lilv_state_new_from_instance`), `worker` extension for plugins that load files.
Debian packages the libraries (`liblilv-dev`); the USB-stick package bundles their sources.

**Audio Unit:** `AudioComponentFindNext` (`aumu` instruments, `aufx` / `aumf` effects); the AUv2 API
also loads AUv3 units (in-process where allowed, otherwise through the system's extension service).
`AudioUnitRender` with an input callback, `MusicDeviceMIDIEvent` with a sample offset,
`AudioUnitSetParameter` / the parameter tree, state through `kAudioUnitProperty_ClassInfo`. Apple's
built-in units (AUDelay, AULowpass, the DLS synth) serve the tests.

**CLAP:** one C header, `clap_entry`, plugin and host interfaces, one ordered event list per block for
notes and parameter changes; the least host code of all.

## 7. Testing

- **Own test plugins**, small and MIT, in `tests/plugins/`: a VST3 gain effect and a sine instrument
  built from the SDK; the same as LV2 (and later CLAP). Tests do not depend on what is installed.
- **Unit tests:** scan (incl. a crashing plugin → block list), load, a sine through the gain plugin
  (exact level), notes into the instrument plugin (pitch), parameter queue, state round trip through a
  saved project, missing-plugin placeholder, offline render equals live render, PHOSPHOR's own code still
  allocation-free with plugins running, plugin allocations counted in the foreign scope.
- **Golden images** for Page X with the test plugins.
- **On the uConsole:** a list of real arm64 plugins (VST3: LSP, Surge XT if built; LV2: x42, LSP,
  Dragonfly) checked per phase, with CPU load and xruns.

## 8. Phases (M10)

| Phase | Content | Size |
|---|---|---|
| P0 | `engine::PluginProcessor`, `PluginRack`, foreign scope in the guard, schema 7 (kind / effect type `PLUGIN`, state files, placeholders), `phosphor_plugins` library | 1 week |
| P1 | VST3 (Linux aarch64 and macOS): SDK dependency, scan child process, `plugins.json`, effects in all slots, state in projects | 1.5 weeks |
| P2 | VST3 instruments: MIDI with offsets, transport | 1 week |
| P3 | Page X: browser, parameters, MIDI learn, automation, commands; tested on the uConsole | 1–1.5 weeks |
| P4 | LV2 (lilv): effects and instruments, state, worker | 2 weeks |
| P5 | Offline render with own instances; latency display; delay compensation | 1 week |
| P6 | Audio Units on macOS | 1–1.5 weeks |
| P7 | CLAP | 1 week |
| later | plugin windows on desktops; out-of-process bridge; multi-output instruments; side-chain | – |

### Status

- **P0** (2026-11-30): done; see PLAN.md M10.
- **P1** (2026-11-30): VST3 hosting in `src/plugins/vst3/` (the SDK's module loader, own fixed-size
  `IParameterChanges`, the SDK's preallocated `EventList`; MIDI CC, channel pressure and pitch bend through
  the plugin's `IMidiMapping`; CC 120/123 end held notes; state blob `PHV3` = component + controller
  state). `phosphor --scan-plugins [--rescan]` scans each module in a child process (`--scan-plugin`,
  180 s timeout per module since P4) into `plugins.json`; a crash or hang blocks the module. `phosphor --probe-plugin <name>`
  plays C4 into one plugin in real time and reports level, CPU per block and audio-thread allocations.
  Saving captures every loaded plugin's state; `--render-audio` makes its own instances. Tested with
  `tests/plugins/phos_test_vst3.cpp` (gain effect, single component; sine instrument, separate
  controller; a module that aborts) on Apple Clang and GCC 12 (Linux loader, `arm64-linux` bundle
  layout). Real plugins on macOS: Pianoteq 7 STAGE and Organteq 2 load and play without audio-thread
  allocations; Analog Lab V loads but stays silent (Arturia's settings folder does not exist on the
  test Mac: probably never activated). Choosing plugins in the UI comes with P3 (commands, Page X);
  until then a plugin is set in `project.json`.
- **P2** (2026-11-30): instrument plugins are no longer split at events. Before each chunk (up to 2048
  frames) the engine looks ahead in its event schedule and hands every plugin-bound event over with
  its frame offset (`Engine::plugins_lookahead`); each plugin renders the chunk once and the
  sub-blocks mix slices of it into the track bus. Transport: tempo, playing, position in quarter notes
  (from the pattern pass, as the sequencer counts), bar start, signature; VST3 also gets
  `projectTimeSamples` and continuous time. CC lanes of a plugin track play the plugin (7, 10, 11 stay
  the track's volume, pan, expression); MIDI program change sets the parameter flagged
  `kIsProgramChange`. Open: effect plugins still process per sub-block, because the track chain
  splits at events (correct, but more calls than needed with dense patterns).
- **P3** (2026-11-30): Page X (docs/screens.md) with BROWSE and PARAMS, the commands of §5.3, MIDI
  learn of any parameter (UI-level, settings.json, applied at frame rate), `PLUGINS SCAN|RESCAN` in
  the background. The SDK-free parameter API (`PluginProcessor::params / param_value / param_text /
  set_param_value / idle`) lives in `engine/plugin.h`; the VST3 processor passes MIDI-mapped and
  output parameter changes back to its controller through an SPSC ring, drained by `idle()` every
  frame. Parameter edits are the plugin's state: they mark the project modified
  (`Workspace::note_outside_edit`) without an undo step. Headless renders and tests use demo plugins
  (`ui/demo_plugin.h`). Checked with Pianoteq 7 STAGE: 2158 parameters, values with its own text.
  Open: **automation of plugin parameters** beyond the controllers a plugin maps itself (P2: CC lanes
  reach `IMidiMapping`). It needs the project to store a mapping CC -> parameter per plugin (schema 8),
  applied on the audio thread so CC lanes and controllers drive any parameter sample-accurately.
  Also open: a parameter filter or jump for plugins with thousands of parameters.

- **P4** (2026-12-01, in progress): LV2 hosting in `src/plugins/lv2/` with lilv 0.28 (serd, sord, sratom,
  zix; all ISC, built by CMake without meson). One lilv world per process (`lilv_world_load_all`, plus
  bundles from `PHOSPHOR_LV2_PATH` loaded on demand); catalog modules are bundles (any folder whose
  manifest names a plugin: setBfree installs `b_synth/` without `.lv2`), class ids are plugin URIs, the
  category comes from the plugin's own `rdf:type` (lv2core's labels need a spec bundle many systems lack).
  Ports: stereo mapping as for VST3, control ports as parameters (log, integer, toggled, enumeration with
  scale points, units; latency / freewheel / notOnGUI hidden), MIDI and `time:Position` through an atom
  sequence built with the forge on the audio thread, parameter changes applied per block. Worker: SPSC
  rings and a polling worker thread (no wakeup from the audio thread); responses after `run()`, then
  `end_run`; synchronous during restore and shutdown. State blob `PHL2` = lilv's Turtle text (port values
  and the state extension; files in plugin state are kept as absolute paths). Tests: `tests/plugins/
  phos_test_lv2.cpp` (gain, sine with worker + state + transport, a crashing and a hanging bundle).
  Real plugins on the Pi 5 (Debian bookworm): ZynAddSubFX, Yoshimi, setBfree and the LSP 1.2.5 bundle
  (134 plugins) scan and play. **LSP 1.2.5 on aarch64**: 18 file-based plugins (samplers, triggers,
  impulse responses / reverbs, room builder) never return from `cleanup()` (a compiled-in endless
  loop); the scan frees each instance on a helper thread with a 1 s limit and flags those
  (`hangs_on_free`), and PHOSPHOR then deactivates them but never calls `cleanup()` (a deliberate leak).
  Open: **ZynAddSubFX effects** always process their nominal block length whatever `frames` is (without
  declaring `bufsz:fixedBlockLength`), so they break under the engine's sub-block effect calls; the
  state round trip and render = live with real plugins are not yet checked.
  2026-12-08: the USB-stick archive (`tools/pack-offline.sh`) bundles the LV2 sources, so uConsole builds
  from it have LV2 hosting without GitHub; `tools/setup-linux.sh --lv2-plugins` installs test plugins.
  Device checklist: `docs/checklists/m10-lv2-uconsole.md`.

## 9. Risks

- **Plugin quality:** plugins that allocate, lock or misbehave on the audio thread cause xruns the host
  cannot prevent; measuring and showing them (§4.5) is the mitigation.
- **Crashes** end PHOSPHOR (in-process); autosave limits the damage.
- **CPU on the CM4 / Pi:** most commercial plugins are desktop-sized; light ones (x42, LSP, Dragonfly)
  fit beside PHOSPHOR. The uConsole measurements decide what to recommend.
- **Few arm64 VST3 plugins:** LV2 covers the gap on the device (hence LV2 second).
- **Plugins that need their own window** to be usable (no or few parameters exposed) are limited until
  plugin windows arrive.

## 10. Decisions (2026-11-30)

| | Question | Decision |
|---|---|---|
| D1 | Formats and order | VST3 → LV2 → AU → CLAP |
| D2 | In-process or out-of-process | in-process; scanning in a child process |
| D3 | Allocation guard and plugin code | approved: counted *foreign* scope per plugin call, own code still aborts |
| D4 | Editing | Page X; primary target the uConsole with Debian; plugin windows later |
| D5 | Page id | X, EXTERNAL |
| D6 | Roadmap | the nearest milestone: M10, started now alongside M9's open items; Windows becomes M11 (ADR 0003) |
| D7 | "VST" on screen | "VST3" as a format label only, no logo, per Steinberg's rules |

## Sources

- [Steinberg: VST 3.8 SDK under MIT (press release, 2025-10-29)](https://ocl-steinberg-live.steinberg.net/_storage/asset/819253/storage/master/Press%20Release%20-%202025-10-29%20-%20VST%203.8%20-%20EN.pdf)
- [VST 3 licensing (Steinberg developer portal)](https://steinbergmedia.github.io/vst3_dev_portal/pages/VST+3+Licensing/VST3+License)
- [Apple: Hosting audio unit extensions using the AUv2 API](https://developer.apple.com/documentation/audiotoolbox/hosting-audio-unit-extensions-using-the-auv2-api)
- [CLAP, the plugin standard by u-he and Bitwig](https://u-he.com/fwd/clap/)
- [Zynthian wiki: LV2](https://wiki.zynthian.org/index.php/LV2)
