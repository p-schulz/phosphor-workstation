# CLAUDE.md — PHOSPHOR

Retro MIDI workstation with a green-phosphor CRT UI, inspired by QasarBeach / Fairlight CMI page workflow. Full spec and milestones: `PLAN.md`. Read it before any work.

Stack: C++20, CMake presets + Ninja, GLFW + OpenGL (CRT post pass only), miniaudio, libremidi, nlohmann/json, Catch2.
Targets: macOS arm64 first, Raspberry Pi 5 prototype device (Linux arm64, M9) second, Windows x64 (M11) third.
External plugins (VST3 → LV2 → AU → CLAP) are M10, first on the uConsole (Debian, aarch64): `docs/plugins.md`.

## Commands

```
cmake --preset mac-debug && cmake --build --preset mac-debug        # configure + build
ctest --preset mac-debug --output-on-failure                         # tests
./build/mac-debug/phosphor                                           # run
./build/mac-debug/phosphor --headless --render-page R \
    --project tests/fixtures/demo.phosphor --out /tmp/page_r.png     # page render
./build/mac-debug/phosphor --render-audio tests/fixtures/demo.phosphor --out /tmp/demo.wav
./build/mac-debug/phosphor --analyze /tmp/demo.wav                   # peak/RMS/DC/centroid
cmake --build --preset mac-debug --target format                     # clang-format, changed lines only
cmake --build --preset mac-debug --target format_branch              # same, everything changed since main
cmake --build --preset mac-debug --target update_goldens             # only when a change is intended
```
Windows: same with `win-debug` / `win-release`.

## Workflow

- Work milestone by milestone (PLAN.md §9), one branch per milestone (`m<N>-<slug>`). Tick checkboxes in PLAN.md as tasks finish.
- Do not start the next milestone until every acceptance criterion passes. If one is unreachable or wrong, stop and explain.
  Exception: M9 and M10 run alongside each other (ADR 0003).
- Deviating from PLAN.md architecture: write a short ADR in `docs/adr/NNNN-title.md` and ask first.
- New dependency: check license (no GPL/LGPL without explicit approval), pin a release tag via FetchContent, add to `docs/deps.md` and `THIRD_PARTY_LICENSES.md`.
- UI work: render affected pages headless, view the PNGs, compare with `docs/reference/` and `docs/screens.md`. List differences in the PR.
- DSP work: unit tests first where a formula exists; render fixture audio and report `--analyze` numbers.
- Project file format changes require a `schemaVersion` bump and a migration.
- Git: commit as the repository's configured git user (Patrick Schulz). Never set author or committer to "Claude". Small commits, imperative subject lines.

## Hard rules — audio thread (`Engine::process` and everything it calls)

- No allocation or deallocation, no locks, no condition variables, no file/console I/O, no logging, no exceptions, no `shared_ptr` releases, no unbounded loops.
- Only preallocated SPSC queues and atomics cross thread boundaries.
- Document → engine via immutable snapshots published by pointer and returned through the release queue (PLAN.md §6.3). The UI thread frees.
- Buffers sized at init for 2048-frame blocks.
- FTZ/DAZ at callback entry.
- The debug allocation guard must stay silent. Never disable it to make a test pass.
- External plugins (M10) are the one exception: calls into a plugin run in the guard's *foreign* scope, which
  counts their allocations per plugin instead of aborting (ADR 0002). Everything else keeps these rules.
- The MIDI-in callback only timestamps and pushes. Nothing else.

## Code conventions

- Namespace `phos::`. `phosphor_core` and `phosphor_ui` must not include GL or device headers.
- RAII, `std::span`, `std::array`; no raw `new` outside pools.
- Units in names: `_hz`, `_ms`, `_frames`, `_ticks`, `_db`, `_cents`.
- Files ≤ ~600 lines.
- clang-format (LLVM base, 4-space indent, 120 columns), applied to changed lines only (`format` / `format_branch`,
  via git-clang-format). Never reformat whole files: the existing code keeps its hand-aligned tables.
- Hardware-inspired code (GB, SNES) cites the source section (Pan Docs / fullsnes) in a comment. Never copy code from emulators or LGPL/GPL libraries.
- Prefer C++ for tools (`--analyze`, golden updates). The owner reads C++ faster than Python.

## Glossary

- **Page** — a full screen (P1, P2, …, PR, PS). **Canvas** — fixed 4:3 indexed framebuffer. **Cell** — glyph grid unit.
- **Light pen** — the mouse, drawing on inverse-video zones.
- **Segment** — one of up to 128 single-cycle frames of a WAVETABLE voice.
- **Instrument** — sound definition. **Voice** — one playing instance from the pool. **Track** — sequencer lane bound to an instrument or MIDI out.
- **Pattern / Section / Song** — sequencer hierarchy. **Snapshot** — immutable compiled engine view of the document.
- **STRICT / FREE** — hardware-limited vs relaxed chip/CMI modes.
- **BRR** — SNES 4-bit ADPCM sample format. **ARAM** — SNES 64 KiB audio RAM budget.

## IP

- No "Fairlight", "CMI" or "QasarBeach" in product name, UI text or logos. No copied assets.
- `docs/reference/` images are layout references only and are never packaged.
- No third-party sample content in the repo.
