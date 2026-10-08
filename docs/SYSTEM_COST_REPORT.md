# System cost report — mobs, drops, inventory and audio (§10)

> Report-only. `tests/mob_cost.c` measures and prints; it gates nothing, and
> **nothing in this document is an RG Nano measurement**. These are desktop
> host numbers from the machine that ran the phase, recorded so "measure
> before optimising" has an answer on file rather than a memory.

## How to reproduce

```
zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I include -I src/game -I src/renderer -I src/platform/rg_nano \
  tests/mob_cost.c -L build/tests -lminenano_testing -lm -o build/tests/mob_cost.exe
MINENANO_SAVE_DIR=build/tests/mob-cost-save \
  build/tests/mob_cost.exe assets/minenano-atlas.ppm
```

On Linux the equivalent is the `AUDIT=1` block in `tests/run.sh`; in
PowerShell the tool rides the `-Audit` tier of `tests/run.ps1`. The simulation
half needs no atlas and no world; the frame half stages the same synthetic
arena as the other renderer harnesses and reports each arm's best of 25
interleaved rounds (every round draws all arms, so host drift lands on all of
them equally).

## Recorded run (host, 2026-10-07, `-O2`)

```
== Minenano system cost — DESKTOP HOST, not the RG Nano ==
frame 240x240 | default render-distance preset | timespec clock

-- mob simulation (mobs_update, dt 0.05 s) --
   0 mobs, flat world, LOS      :    0.000 ms/call
   6 mobs, flat world, LOS      :    0.001 ms/call  (  0.12 us/mob)
  12 mobs, flat world, LOS      :    0.001 ms/call  (  0.11 us/mob)
  24 mobs, flat world, LOS      :    0.003 ms/call  (  0.12 us/mob)
  24 mobs, flat world, no LOS    :    0.003 ms/call
  24 mobs, walled world (bumping):    0.003 ms/call

-- mobs through the game (arena, real world LOS) --
  update,  0 mobs               :    0.001 ms/call
  update, 24 mobs               :    0.004 ms/call  (delta +0.003, +0.14 us/mob)

-- drops (game_update, dt 0.05 s) --
  update, 0 drops               :    0.001 ms/call
  update, 64 drops              :    0.002 ms/call  (delta +0.001)

-- 240x240 frames (voxel_renderer_draw) --
   arm                          |      best |      mean |    delta
  baseline (no mobs, no drops)  |    13.926 |    14.499 |        -
  + 24 mobs                    |    14.052 |    14.562 |  +0.126
  + 64 ground drops            |    14.093 |    14.589 |  +0.167
  inventory open                |    14.066 |    14.467 |  +0.140

-- inventory pool, audio --
  inv_add(1), empty pool        :    49.43 ns/op
  inv_add(1), full 36-slot pool :    48.98 ns/op
  audio event, SOUND OFF        :    0.001 us/event
  audio event, enabled          :    0.001 us/event  (device available: 0 — host has no /dev/dsp)

DESKTOP NUMBERS. Nothing here is a device measurement or a gate.
```

## Reading the numbers

- **Mob simulation is not a frame cost.** The whole pool at its cap (24 mobs)
  costs ~3 µs per update on the pure module and ~4 µs through `game_update`
  with the real world-read LOS — about 0.03 % of a 14 ms host frame. LOS is
  the difference between the two arms: 0.25-block samples, as
  `game_mob_los` runs them. Nothing here needs a mob budget or a mob tick
  decimation.
- **Drops are cheaper than their billboards.** 64 live entities cost ~1 µs
  per `game_update`; the 64 billboards they draw cost ~0.1–0.17 ms of a
  frame in the recorded run (0.5–1.2 %), which is the entity pass, not the
  simulation.
- **The occlusion rays are free next to the world walk.** 24 mobs add
  ~0.03–0.13 ms of frame time (2–4 rays per mob, at most 48 rays against a
  57 600-ray frame). The two-ray rule the audit adopted costs nothing
  measurable.
- **The open inventory pane costs ~0.05–0.14 ms** — under 1 % of the frame,
  and it replaces the held-item draw while it is open.
- **Audio with the shipping default (SOUND OFF) is ~1 ns per event**, i.e.
  the callback reaches the disabled path and returns. The "enabled" arm still
  reads ~1 ns because the host has no `/dev/dsp`; on the device that arm is
  the real write, which is why the arm is printed with the device-availability
  flag rather than as a number.
- **Inventory operations are tens of nanoseconds** (36-slot scan included),
  which is why pickup, crafting and the furnace can keep calling the pool
  helpers per item without a cache.

## What this buys the phase

The audit's open question was whether the new systems hide a cost that would
force a rewrite later. On the evidence above: no. Every new system is in the
microseconds, the two system costs that show up in a frame (entity billboards
and the inventory pane) are around or under one percent, and the per-mob cost
is flat with population (0.11–0.14 µs/mob from 6 to 24 mobs). The device
portrait can still change the absolute numbers — it changes everything — but
not the order of magnitude relationship that a rewrite decision would hinge
on. Re-measure on the Nano before any mob-count or drop-count cap is invented;
do not cap from this table.
