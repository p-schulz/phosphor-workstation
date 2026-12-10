# ADR 0003: Plugins as M10, started alongside M9

Date: 2026-11-30. Status: accepted (owner decision D6, `docs/plugins.md` §10).

## Context

CLAUDE.md lets the next milestone start only when every acceptance criterion of the current one passes.
M9 (the prototype device) is in progress: the Linux build runs on the uConsole, but the kiosk start-up,
the OpenGL ES renderer, the controls board and the built hardware are open, and some of them wait for
parts. The owner wants plugin hosting (ADR 0002) in the nearest milestone possible, with the uConsole
as the primary target.

## Decision

- Plugin hosting becomes **M10** and starts now, on its own branch `m10-plugins`.
- M9's open items continue alongside it; M9 keeps its acceptance criteria and its branch.
- Windows hardening and desktop packaging become **M11**.
- This is an explicit exception to the one-milestone-at-a-time rule for M9 and M10 only.

## Consequences

- Two milestones are open at once; PLAN.md says so at M9 and M10.
- `m10-plugins` starts from `m9-pi-device` (which is not merged yet), because plugins build on the
  Linux work; merges stay the owner's call.
- Later documents that mention "M10" for Windows now mean M11.
