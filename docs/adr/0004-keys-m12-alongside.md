# ADR 0004: Modelled keys as M12, started alongside M9–M11

Date: 2026-12-07. Status: accepted (owner request, 2026-12-07).

## Context

CLAUDE.md lets the next milestone start only when every acceptance criterion of the current one passes;
ADR 0003 made an exception for M9 and M10. M9 (device), M10 (plugins, P3 automation and P4–P7 open) and
M11 (Windows) are not finished. The owner wants built-in electric and acoustic piano models now: the
existing E.PIANO preset is a subtractive patch, and external plugins (M10) are not the answer for
the device or for offline renders.

## Decision

- Modelled keys become **M12** (PLAN.md §7.3 EPIANO / PIANO, §9 M12) and start now on `m12-keys`.
- M9, M10 and M11 keep their acceptance criteria and branches and continue alongside.
- This extends the exception of ADR 0003 to M12 only.
- No new dependency: the models are own code (waveguides, modal resonators, FM), the soundboard
  response is generated, no sampled content.

## Consequences

- Four milestones are open at once; PLAN.md says so at M12.
- `m12-keys` starts from `m9-arch-linux` (which carries the M10 work and is not merged yet); merges stay
  the owner's call.
- M12 needs a project `schemaVersion` bump. If M10 P3's automation map (proposed schema 8) lands first,
  M12 takes the next number; the migrations stay independent (each only adds fields).
