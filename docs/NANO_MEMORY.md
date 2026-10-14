# RG Nano memory

**Status:** the source-level budget below is derived from the code and verified
by the harness. **Resident set size on the RG Nano has not been measured** — no
such number exists in this repository. The instrument that produces it is in
place (see §5); running it is the remaining step.

Everything here distinguishes three things that are routinely conflated:

| | What it is | Where it comes from |
|---|---|---|
| **Static** | Arrays the binary reserves at load | the source, counted below |
| **Pool** | Bounded caches allocated at startup | `game_alloc`, counted below and printed by the harness |
| **RSS** | What the process actually holds, kernel and allocator included | `/proc/self/statm`, on the device only |

The first two are arithmetic and do not drift. The third is a measurement, and
it is larger than the other two added together — which is the whole reason this
file refuses to call an array total "RAM of the process".

---

## 1. Static arrays in the device binary

| Array | Bytes | Note |
|---|---:|---|
| `texture_atlas[ATLAS_BYTES]` | 131,072 | 128x256 RGBA PAM, loaded once |
| `render_buffer[MAX_RENDER²]` | 230,400 | used only when the internal resolution is below native |
| **Total static** | **361,472** | |

Not in the device binary, and worth stating because it is easy to assume
otherwise: `lod_source_map[57,600]`, `LodStats` and the trace hooks are compiled
under `MINENANO_TESTING`, which `build.ps1` and `scripts/build.sh` never define.
The release step checks the ARM binary for the absent symbols.

The framebuffer itself is `mmap`ed `/dev/fb0` (240x240x4 = 230,400 bytes), not a
static array; whether the kernel double-buffers it shows up in RSS, not here.

## 2. Bounded pools allocated at startup

| Pool | Count | Bytes each | Total |
|---|---:|---:|---:|
| Detailed chunk columns | 25 (5x5) | 32,768 blocks + 32,768 meta + 256 biome + 8 occupancy + ~20 bookkeeping ≈ 65,820 | **≈ 1,645,500** |
| LOD1 cache chunks | 49 slots (7x7), 45 resident typical | 16,384 cells + ~32 bookkeeping ≈ 16,416 | **≈ 804,400 at full residency (≈ 739,900 typical)** |
| LOD2 cache chunks | 49 slots (7x7), 48 resident typical (1 pruned) | 8,192 cells + ~48 bookkeeping ≈ 8,240 | **≈ 403,900 at full residency (≈ 395,700 typical)** |

`lod_bytes()` reports the second figure exactly, and the automated benchmark
prints it in every CSV row: **810,088 bytes** including the `Lod` header and the
per-chunk array at full residency. With the E.1 prune armed and synced the same
call reports exactly 4 x 16,384 = 65,536 bytes less (45 resident, 4 released).
The pool is fixed at 49 slots, not a cache that grows, and the suite verifies
the horizon keeps working at either residency — which is the property the
distant level exists to provide.

`world_ready_count()` reports the first pool's occupancy and the suite prints it
alongside: **25 of 25 columns** resident in every measured configuration, i.e.
the detailed window is full and the distant level cost it **zero extra
columns**. `docs/LOD1_PERFORMANCE.md` §5 records the same result from the other
direction: the LOD1 cell count fell 49% with the occupancy skip and the resident
column count did not move.

Pools are allocated once in `game_alloc` and never resized. The 7x7 detailed
window (49 columns, ≈ 3.2 MiB) builds with `-DMINENANO_WIDE_WINDOW=1` but
ships **disabled**: the host A/B (`docs/WINDOW77_AB_REPORT.md`) is clean
(49/49 resident, identical saves, prune 40/9) and the LOD2 gate it waited on
is satisfied, so what keeps it off is the device run (memory + walking
hitch on hardware), not missing code or host data.

### What grows with distance

Nothing. Render distance, fog distance and texture distance change how far a ray
walks, not how much is resident. The only pool that grows with the view is the
LOD1 cache, and it is fixed at 49 chunks covering 224x224 blocks — comfortably
past the FAR preset's 96-block fog.

## 3. What is not counted above

Stated explicitly, because a budget that lists only its own arrays is a budget
that lies:

- **libc and the allocator.** Static musl, but `malloc` bookkeeping and the
  malloc arena are real bytes on a 64 MB device.
- **The region store.** `r.<x>.<z>.mnr` files are read and written through
  buffers sized for one section at a time, plus a two-slot index. Small, but not
  zero, and not counted here.
- **The mapped framebuffer** (§1).
- **The kernel.** Not this process's problem, but it shares the same 64 MB.
- **Autosave and save/load temporaries**, which peak during a save, not during
  play. A save-time peak is the number that decides whether a save can fail on
  a 64 MB device, and nothing here has measured it.

## 4. Why the pools are bounded this way

The detailed window is the expensive one (≈ 1.6 MiB for 5x5 = 80x80 blocks) and
it is exactly the thing that cannot grow. That constraint is what shaped the
distant level: `lod1_derive_cell` generates a 2x2x2 cell from the seed and the
global coordinate alone, with no reference to the resident window, so extending
the horizon costs LOD cache bytes and not detailed columns. See `docs/LOD1_DEBUG.md`.

## 5. How to get the real number on the device

Two instruments, both on the panel, neither requiring a shell:

1. **`START` → `PERF OVERLAY` → `ON`.** Shows `RAM <n>K`, read from
   `/proc/self/statm`, refreshed four times a second, and `RAM --` when the
   platform cannot report it. It is a live figure for whatever the player is
   doing, including a save.
2. **`START` → `CALIBRATE`** *(no longer a game feature — see the note below).*
   Runs the fourteen timed stages and writes
   `nano_profile.txt` into the save directory next to `world.dat`. That file
   carries **`resident_kib`**, the same RSS reading, next to the timings, so the
   device's memory figure and its performance figure come from one session and
   one process instead of two runs that may not be comparable.

> **Note.** The `CALIBRATE` pause-menu entry was removed, so instrument 2 is not
> reachable from a normal game session. The module (`src/game/calib.c`) and its
> host self-test still exist and are still built by the host suite, so the
> instrument can be reattached to a harness or debug build; it is excluded from
> the ARM shipping build. Instrument 1 (`PERF OVERLAY`) is the one available in
> the shipping game. See `docs/NANO_PERFORMANCE_PROFILE.md` §1.

**Measured, 2026-09-25, twice: `resident_kib` = 3,568 KiB and 3,636 KiB** (3.5
MiB) in the two sessions, each from the same session as its frame times — see
`docs/nano_profile-rg_nano-2026-09-25.txt` and `-v2.txt`. The 68 KiB between them
is the world the second session was standing in, not a change in the pools. The pools this document accounts for
come to about 2.7 MiB, so roughly **0.8 MiB is everything the accounting does not
name**: libc and the allocator, the mapped framebuffer, the region store, the
stacks and the save buffer. On a 64 MB device that is the interesting half of the
figure and it is now a measurement rather than a warning about one.

Reproduce the pool numbers on any host:

```text
./run-performance-suite.sh            # prints lod_bytes per row in build/perf-host.csv
```

The two pool columns in that CSV (`lod_bytes`, `lod_ready_chunks`,
`world_ready_columns`) are deterministic: a change in any of them between runs
is a real change in the resident set, not noise.
