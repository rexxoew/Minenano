# SD I/O scheduler — instrumentation + v1 (READ > WRITE > RELIGHT)

Status: **implemented, host-measured, NOT adopted** (device proof pending —
see §7). No commit associated; working tree only.

## 1. Why (evidence, not assumption)

Walk bot (4000 frames, device-lateness faked, lighting on), legacy order:

- `reads=1408 (188.8ms) writes=160 (145.7ms) fsyncs=24 (294.5ms)`
- opens 52 (186.6ms, 3.6ms avg — region open + 16 KiB index read is not free)
- max single op: READ 116.3ms; fsync average **12.3ms on a desktop SSD**
- loading-wall frames: 61/4000; worst frame 116.8ms

Two readings: (a) fsync already averages double-digit ms on fast storage —
on microSD that is hundreds of ms, matching the field's ~579ms spike
class; (b) a single section read can exceed the whole frame budget, so the
problem is operation latency interacting with the frame, not bulk
throughput. Hence: order operations, don't just do fewer of them.

## 2. FASE 1 — instrumentation (shipped in this tree)

- `region_store.h`: `RegionIoStats` (read/write/fsync/open ns + counts,
  max single stall + kind) + `region_store_drain_io_stats()` (accumulate
  and zero; called before handle close/switch and on poll).
- Timing points: `sync_file` body (every fsync, all callers),
  `storage_read`/`storage_write` whole calls (read/write buckets; read
  includes an occasional region open on switches, open is broken out
  separately), `store_for` around `region_store_open`.
- `save.c`: session totals + `game_io_stats()` (drains open handle first;
  queue depths from the world: `world_load_pending()` [new] for reads,
  `world_dirty_count()` for writes).
- `game.h`/`game.c`: per-overlay-window ms + counts + session max, sampled
  in `game_perf_sample` exactly like FPS.
- Overlay: two lines under STALL — `IO R../W../F..MS` (windowed) and
  `N../MAX <op> ..MS` (counts + session worst, red past 33ms).
- Cost: 2 clock reads per storage op (~80ns); zero when idle.

## 3. FASE 2 — scheduler v1 (no format change, no threads)

`world.c`: pick is now READ (unloaded/loading) > WRITE (dirty flush) >
RELIGHT, nearest-first inside each class, plus read preemption: an
in-flight flush yields after the current section when a load is pending
(the orphaned partial is never indexed; the next begin abandons it and
the retry regenerates from RAM — the self-heal from the region-store
fix). Legacy single-phase order restored by
`world_set_scheduler_phased(0)` (harness A/B only, default ON).

Deliberately NOT in v1: mid-read preemption, read coalescing across a
region, fsync batching, threads. Each is a separate phase with its own
measurement.

## 4. FASE 4 — host A/B (same seed/route/scenario, 4000-frame walks)

| | legacy order | phased (v1) |
|---|---|---|
| loading-wall frames | 61 | **42 (−31%)** |
| blocked (forward, no move) | 212 | 154 |
| crossings / shifts | 28 / 10 | 26 / 9 |
| io op counts (r/w/f/o) | 1408/160/24/52 | 1376/152/23/47 |
| worst frame | 116.8ms | 311.6ms |
| fsync avg | 12.3ms | 33.4ms |

Read honestly: traversal fluidity improved (loading −31%, zero errors);
io **millisecond** totals are host-disk noise (same op counts cost 2.6x
more wall time run to run on this workstation — fsync share of the totals
is the stable signal, 34–40% in both arms). Max-hitch on host is
environmental and cannot gate here; the device decides.

Correctness gates green: fast suite (rebuild), new `test_world.c`
preemption-liveness block (no ping-pong, no loss), new
`test_region_store.c` abandon-heal block, `test_streaming_order`
(6 shift paths, 0 differing pixels), `test_game`, `test_persistence`
(manual deep runs). Streaming order never changes bytes — only timing.

## 5. What the overlay now answers on the Nano

`IO R/W/F ms` (per refresh) + `N r/w/f` + `MAX <op> ms` (session worst):
which operation class owns slow frames, fsync frequency/cost (the
batching argument), open cost on region switches, and queue depths via
`game_io_stats()` for harness runs.

## 6. Explicitly deferred (next phases, in order)

1. Coalesce reads by MNR2 region (group by file, sort by offset) — only
   after v1 proves out on device.
2. fsync batching (dirty queue → appends → one commit) preserving the
   two-slot/checksum recovery — needs the device fsync numbers from §5.
3. Directional prefetch (cheap LOD-far, normal near, urgent immediate).
4. Threads — only if ordering + batching still leave stalls.

Untouched per phase rules: MNR2 format, LOD2, worldgen, palette, mobs,
crafting, FAR rendering.

## 7. Device checklist (yours) + gate

Same walks as §4 on the handheld, watching the two new overlay lines:
continuous walk across shifts, direction changes, stop-at-horizon, mining
bursts, autosave. ADOPT iff: loading_wall down, max hitch down, no
save/load regression, no corruption, no visual difference, reproducible
on the Nano.
