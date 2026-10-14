# 7x7 detailed-window A/B (host, 2026-10-09)

Built `tests/window77_ab.c` twice (default 5x5 vs `-DMINENANO_WIDE_WINDOW=1`),
same seed/pose/atlas, one process each. The harness asserts what must hold
at either width; the table below is what the flip decision needs.

| | 5x5 (shipping) | 7x7 (switch) |
|---|---|---|
| resident columns | 25/25 | 49/49 |
| column pool (measured) | 1,657,800 B | 3,249,288 B (+1,591,488) |
| save/load round-trip | identical | identical |
| LOD1 prune off | ready 49, bytes 810,112 | ready 49, bytes 810,112 |
| LOD1 prune on | ready 45, pruned 4, bytes 744,576 | ready 40, pruned 9, bytes 662,656 |
| fan haze off/on (160 rays) | 29/29 | 29/29 |
| one frame, ms (single sample) | 32.00 | 21.00 |

Reading:

- The window flip is logic-clean: full residency, identical saves, identical
  haze, prune scaling as designed (a 112-block window swallows nine 32-block
  LOD1 chunks instead of four).
- The 7x7 pool is ~3.1 MiB against the measured 3,568 KiB device RSS (§5 of
  `docs/NANO_MEMORY.md`, 64 MB device): arithmetically comfortable, but RSS
  was measured 5x5 and allocator behaviour is not arithmetic — the flip
  still waits on a device run (memory + walking hitch), per the frozen rule.
- The frame-ms delta is one host sample each way (shared workstation,
  run-to-run variance of a few percent applies, plus scene caching): do not
  quote it as a speedup, only as "no host blowup".
- The suite always builds the 5x5 default; `build.ps1`/`scripts/build.sh`
  never define the switch.

Remaining step (device only): run this harness on the RG Nano (`--device`
builds exist for the hardening suite; this one needs the same treatment),
record RSS + walking-hitch, then flip the default.
