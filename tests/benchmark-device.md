# Device benchmark — build and run on the RG Nano

**Status: cross-compile verified on the host (2026-09-25); NEVER run on
hardware.** Host numbers in `docs/PERFORMANCE.md` do not substitute for this
run. All commands below were executed (build side) on Windows 11 with
Zig 0.13.0 from the repository root.

## 1. Build the ARM binaries (host)

```powershell
# Render-stage benchmark: avg / median / p95 per frame
zig cc -target arm-linux-musleabihf -mcpu=cortex_a7 -O2 -DNDEBUG `
  -fno-math-errno -ffp-contract=fast -Wall -Wextra -static "-Wl,--strip-all" `
  -I include -I src/game -I src/renderer -I src/platform/rg_nano `
  tests/benchmark_renderer.c src/game/game.c src/game/save.c `
  src/game/world.c src/game/region_store.c src/game/worldgen.c src/game/lod.c `
  src/renderer/sky.c src/renderer/voxel_renderer.c src/renderer/mob_model.c `
  -lm -o build/tests/benchmark_renderer_arm

# Stage profile with REAL /dev/fb0 present (sim + render + present + total)
zig cc -target arm-linux-musleabihf -mcpu=cortex_a7 -O2 -DNDEBUG `
  -DMINENANO_DEVICE_FBDEV -fno-math-errno -ffp-contract=fast -Wall -Wextra `
  -static "-Wl,--strip-all" -I include -I src/game -I src/renderer `
  -I src/platform/rg_nano `
  tests/profile_stages.c src/game/game.c src/game/save.c `
  src/game/world.c src/game/region_store.c src/game/worldgen.c src/game/lod.c `
  src/renderer/sky.c src/renderer/voxel_renderer.c src/renderer/mob_model.c `
  src/platform/rg_nano/fbdev.c `
  -lm -o build/tests/profile_stages_device_arm
```

Notes:

- **The source list must include `world.c`, `region_store.c`, `worldgen.c` and
  `lod.c`.** They were added after these commands were first written; the
  original four-file list no longer links.
- **Do not add `-std=c11` for the Linux target.** It hides POSIX declarations
  (`clock_gettime` in the timers, `fileno` in `save.c`) and the build fails. The
  host scripts (`benchmark-renderer.ps1`, `profile-stages.ps1`) keep `-std=c11`
  only because the Windows target compiles the `_WIN32` branches instead.
- Expected artifacts (2026-09-25): `benchmark_renderer_arm` 134,244 bytes,
  `profile_stages_device_arm` 151,636 bytes. Both static, ELF32 ARM EABI5
  hard-float, no `PT_INTERP` — the same ABI checks `verify-opk.ps1` applies to
  the game binary. Neither contains the `MINENANO_TESTING` instrumentation.
- Without `-DMINENANO_DEVICE_FBDEV` the profiler falls back to a simulated heap
  present (host behaviour). On the device always pass the flag.

## 2. Copy to the device

Transfer these three files by whatever the firmware allows (SD card slot, USB
mass storage, or `scp` if sshd is running — this depends on the exact RG Nano
firmware and is itself part of what must be validated):

- `build/tests/benchmark_renderer_arm`
- `build/tests/profile_stages_device_arm`
- `assets/minenano-atlas.ppm` (131,141 bytes, PAM P7 — must be the exact file
  the game ships, or the renderer rejects the atlas)

Then, in a shell **on the device** (SSH, serial console or terminal app):

```sh
chmod +x benchmark_renderer_arm profile_stages_device_arm
export MINENANO_SAVE_DIR=/tmp/minenano-bench
mkdir -p "$MINENANO_SAVE_DIR"
```

`MINENANO_SAVE_DIR` matters: the harness calls `game_init`, which probes a
writable save location. Pointing it at `/tmp` keeps the run independent of SD
card writability (which is unverified on device — tracked as IMP-15).

## 3. Run the stage profile (real present)

```sh
./profile_stages_device_arm minenano-atlas.ppm 60 240
./profile_stages_device_arm minenano-atlas.ppm 60 200
./profile_stages_device_arm minenano-atlas.ppm 60 176
./profile_stages_device_arm minenano-atlas.ppm 60 160
```

Arguments: `profile_stages <atlas> [frames] [resolution]`. The first line of
output must show `present source: real /dev/fb0 (...)` — if it says
`falling back to the simulated present`, `/dev/fb0` could not be opened and the
present stage is not a device measurement. Record, per resolution:

- game simulation (ms, mean)
- voxel render (ms, mean)
- framebuffer present (ms, mean) — now the real RGB565 conversion + mmap write
- total frame (ms) and FPS

## 4. Run the render benchmark

```sh
echo 'day_phase,width,height,frames,average_ms,median_ms,p95_ms,average_fps' > device-benchmark.csv
for res in 240 200 176 160; do
  for phase in 0.00 0.25 0.50 0.75; do
    ./benchmark_renderer_arm minenano-atlas.ppm 300 $res $phase >> device-benchmark.csv
  done
done
cat device-benchmark.csv
```

Arguments: `benchmark_renderer <atlas> [frames 5..10000] [resolution]
[day_phase 0..1)`. 300 frames per cell keeps the whole matrix (~2–4 minutes on
device, estimate) reasonable; raise to 1000 for a steadier p95 once a first
pass succeeds. `day_phase` 0.00/0.25/0.50/0.75 = midnight/sunrise/noon/sunset.

## 5. Measure memory on the device

```sh
grep -E 'MemTotal|MemFree|MemAvailable' /proc/meminfo        # before
# start a long benchmark run (e.g. frames=1000) in one shell, then:
pidof benchmark_renderer_arm
grep -E 'VmPeak|VmHWM|VmRSS' /proc/<pid>/status              # during
grep -E 'MemTotal|MemFree|MemAvailable' /proc/meminfo        # after
```

Compare with the source-level budget in `docs/MEMORY.md` (~3.08 MB
reserved/allocated, of which ~2.85 MB is the active set: the 25-column detailed
cache, the LOD1 cache at 805,984 bytes, the framebuffer and the atlas). None of
those figures has been confirmed against real RSS on the handheld. The
`PERF OVERLAY` in section 6 reports RSS directly, which is the figure that
actually matters.

## 6. In-game measurement with the performance overlay

**This is the primary procedure for the LOD1 decision.** The harnesses in
sections 3 and 4 render synthetic frames; the overlay reports the frame rate
and memory of the *actual game*, in the configurations a player will use, and
it needs no shell — which matters because shell access on the RG Nano depends
on the firmware.

Open `START` → `PERF OVERLAY` → `ON`. Three lines appear on the left:

```text
FPS 58  17MS
RAM 2840K
STALL 3
```

- **FPS** and **MS** are averaged over the last quarter second and refreshed
  four times a second.
- **RAM** is the process's resident set size, read from `/proc/self/statm`.
  It reads `RAM --` if the platform cannot report it — that is not a zero, it
  is "unavailable", and it must be recorded as such.
- **STALL** appears only when the fixed-step loop had to drop simulation work
  because a frame overran its substep budget. An average frame time hides
  these; a player feels them. Record the count.

The overlay also draws over the pause menu, so toggling it gives immediate
feedback. It is runtime-only and never written to `minenano.cfg`.

### 6.1 The matrix

For each cell: let the scene settle for a few seconds, then read the overlay
over ~10 seconds and write down the **worst** and **typical** FPS, the typical
MS, and RAM.

| | LOD ON, NORMAL | LOD ON, FAR | LOD OFF, NORMAL | LOD OFF, FAR |
|---|---|---|---|---|
| standing still, looking at the horizon | | | | |
| walking forward | | | | |
| turning the camera continuously | | | | |
| looking at the sky | | | | |
| looking down at the ground | | | | |
| looking at water | | | | |

`RENDER DIST` is in the pause menu; `LOD OFF` is not exposed in the game — use
the ARM harness (`tests/lod_benchmark.c` has no ARM build; the equivalent
on-device A/B is `benchmark_renderer_arm` with `LOD` disabled at compile time,
or simply compare NORMAL against FAR, which is the decision the player
actually has to make).

Also record, once per resolution (`RENDER SIZE` 240 / 200 / 176 / 160 / AUTO):

- the FPS the `AUTO` ladder settles on,
- whether the image visibly pulses while the ladder adapts,
- whether `FPS LIMIT: 30` holds a steady 30 or stutters.

### 6.2 Record sheet

```text
firmware / OS:                 ______________________
date:                          ______________________
render size:                   ______________________
fps limit:                     ______________________

cell            worst FPS  typ FPS  typ MS   RAM KiB   STALL   notes
LOD ON  NORMAL  __________ ________ _______ __________ _______ ___________
LOD ON  FAR     __________ ________ _______ __________ _______ ___________
LOD OFF NORMAL  __________ ________ _______ __________ _______ ___________
LOD OFF FAR     __________ ________ _______ __________ _______ ___________
```

## 7. Physical control test

The L machine is fully covered by host tests (`tests/test_input_tap_hold.c`),
but how the press/release split *feels* is a hardware decision. The rule is
partner-driven: releasing `L` places, and `L` is the modifier only while a
chord partner is pressed during the press. With `PERF OVERLAY: ON` so the frame
rate is visible:

1. **Tap `L` repeatedly** with the selected block aimed at a valid face. Every
   deliberate tap must place exactly one block — including slow, deliberate
   presses near a second. Ten taps → ten blocks.
2. **Hold `L`** for a second and release without touching another button. The
   release must place one block; `[L]` must NOT appear while L is merely held.
3. **While turning the camera** (hold A/Y) or **strafing** (hold left/right),
   tap `L`. The block must still be placed — an already-held camera/strafe
   button is not a chord.
4. **Chord `L` + each of A, B, X, Y, left, right**, i.e. press the partner
   *after* `L`. Each must perform its modified action, `[L]` must appear, and
   the release must not place a block.
5. **Press `L` and a partner in the same instant** (as close as you can). It
   must behave as a chord, never as a place.
6. **Spam `L` as fast as possible** for ten seconds. No release may place more
   than one block, and no press may place and chord at once.

Record any case where the machine misinterpreted a press.

## 8. Also measure (not covered by the overlay)

- Time world generation at startup (synchronous before the first frame).
- Verify the save/load round-trip in the firmware's actual writable directory.
- Whether the microSD stalls show up as `STALL` counts while walking.

## 9. What to report back

The record sheet from 6.2, the control-test notes from 7, the four profiler
outputs and `device-benchmark.csv` from sections 3–4, the `/proc` memory
numbers from section 5, the firmware/OS name, and whether `/dev/fb0` reported
16-bit RGB565. Enter the results into the device section of
`docs/PERFORMANCE.md`. Until that happens, every performance claim in this
repository stays **host-only**.
