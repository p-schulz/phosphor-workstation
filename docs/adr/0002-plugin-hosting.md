# ADR 0002: Hosting external plugins (VST3, LV2, Audio Units, CLAP)

Date: 2026-11-30. Status: **accepted** (owner decisions D1–D7, `docs/plugins.md` §10). Milestone: M10 (ADR 0003).

## Context

The owner wants PHOSPHOR to host external instruments and effects, in the order VST3, LV2, Audio Units,
CLAP, with the uConsole (Debian bookworm, aarch64) as the primary target. PLAN.md
has no plugin hosting: every sound source and effect is PHOSPHOR's own code, and the audio thread runs
only code that follows the hard rules of CLAUDE.md. Since VST 3.8 (2025) the VST3 SDK is MIT-licensed;
Audio Units are part of macOS.

## Decision

- A new library `phosphor_plugins` (app level) implements the formats; `phosphor_core` and
  `phosphor_ui` see only an abstract `engine::PluginProcessor` and stay free of SDK headers.
- New instrument kind `PLUGIN` and effect type `PLUGIN` (every slot); plugin state in the project
  bundle (`schemaVersion` 7, with migration); missing plugins become silent placeholders that keep their
  state.
- Instances are owned on the UI thread and referenced by snapshots; destroyed only after the last
  snapshot using them came back through the release queue (PLAN.md §6.3). Parameter changes cross
  threads only through preallocated SPSC queues.
- Plugins are hosted in-process; scanning runs in a child process with a block list.
- **Exception to the real-time rules (approved by the owner):** calls into a plugin run inside a
  *foreign* scope of the debug allocation guard, which counts and reports allocations per plugin instead
  of aborting. PHOSPHOR's own audio code stays under the full rules.
- Page X, EXTERNAL, is the plugin editor: every parameter as a field, MIDI-learnable. Plugin windows
  (native editors) come later, on desktops only.

## Consequences

- New dependencies: the VST3 SDK (MIT) and lilv with serd, sord, sratom, zix (ISC), pinned via
  FetchContent and listed in `docs/deps.md` and `THIRD_PARTY_LICENSES.md`; AU needs only system
  frameworks, CLAP only its MIT header.
- Third-party code on the audio thread: xruns caused by plugins become possible; they are measured and
  shown per plugin. A plugin crash ends the program (autosave recovers the project).
- Offline rendering creates its own plugin instances from state.
- On the uConsole and the device, plugins are played through Page X and MIDI controllers; LV2 covers
  the plugins that exist for arm64 Linux.
