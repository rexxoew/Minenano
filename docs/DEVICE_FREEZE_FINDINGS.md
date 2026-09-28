# The freeze at ~5-6 minutes: what was found and what was changed

**Reported:** *"depois de um tempo jogando ele trava no nano, tipo uns 5-6 mins
depois que vou andando e começo a construir."*

**Verdict:** a progressive/periodic stall, not a deadlock. Every loop in the
streaming, lighting, save and render paths has a hard iteration cap or a
monotone-progress guard, and the one deliberate cycle risk (the section skip)
carries an explicit strict-progress check. One cause was found, verified in the
code, and **fixed**; a second was investigated, and the mechanism turned out not
to exist.

---

## 1. Fixed: LOD2 was generated on every substep and nothing read it

**The mechanism.** `game_alloc` created the LOD2 cache unconditionally, so
`game->lod2` was never NULL in the shipping program — even though the renderer's
LOD2 is a prototype that is **off by default**
(`lod2_enabled = 0`, `voxel_renderer.c`) and no ray ever samples it.
`game_step_lod` then streamed it on every call:

```c
static void game_step_lod(Game *game) {
    if (game && game->lod) (void)lod_stream_step(game->lod);
    if (game && game->lod2) (void)lod2_stream_step(game->lod2);   /* always */
}
```

and `game_load_progress` calls `game_step_lod` **once per simulation substep** —
up to `MAX_SUBSTEPS = 5` per rendered frame, and at 14 FPS the frame loop really
does run four substeps.

**Why it is expensive.** One `lod2_stream_step` generates one whole chunk:

- `lod2_generate_chunk` walks `LOD2_CHUNK_CELLS = 16 x 32 x 16 = 8,192` cells;
- each cell calls `lod2_derive_cell`, which calls `lod1_derive_cell` **eight
  times** (`LOD2_CELLS_PER_LOD1 = 2` per axis, cubed);
- so **65,536 `lod1_derive_cell` calls per chunk**, each of which evaluates
  `worldgen_surface_height` several times and up to 32 `worldgen_block_at` calls.

Filling the 7x7 LOD2 window is 49 chunks, and walking re-centres it
(`lod2_request_window` in `game_update`), which invalidates an edge and starts a
fresh burst. That is work delivered in the frame loop, in bursts, for a cache
the renderer never reads. It is the best match for "it locks up while I walk".

**The fix.** `game_alloc` no longer creates the cache. A new
`game_set_lod2_enabled(Game *, int)` creates or destroys it, and `main.c` asks
the renderer:

```c
(void)game_set_lod2_enabled(&game, voxel_renderer_lod2_enabled());
```

With the flag off, `game->lod2` stays NULL and `game_step_lod`'s existing NULL
check skips the stream step entirely. Nothing else changes: `lod2_enabled` was
already 0, so the frames are identical, and the LOD2 prototype can still be
turned on for an experiment by flipping the renderer flag.

## 2. Investigated, and the suspected mechanism does not exist

The other candidate was the save path: `region_store_commit_write_column` ends in
a real `fsync` on the microSD (`region_store.c`, `sync_file`), `AUTOSAVE_SECONDS`
is 90, and `autosave_update` only saves once `state_revision` has changed — i.e.
only after the player builds. 90 s x 4 = 6 minutes, which matches the report.

**What the code actually does, though, is already incremental.** The frame loop
calls `game_load_progress` once per substep, which calls `world_stream_step`
once, and `pick_next_column` prioritises *any* column needing work — dirty
columns included — by distance. So the dirty queue drains continuously during
play at roughly one section write per substep; `game_save`'s
`flush_dirty_columns` then finds little left to do. A full column is eight
section writes and **one** fsync (only the last section commits).

**No change was made here, deliberately.** Bounding the autosave's drain would
mean writing the manifest before every dirty column is on disk, and the manifest
carries `state_revision`: the game would claim a revision whose blocks are not
durable. That is a correctness risk taken to fix a hypothesis that the code does
not support. What is worth doing instead is measuring it on the device — see §3.

## 3. What to measure next, on the device

The `PERF OVERLAY` already reports FPS, frame ms, RSS and the fixed-step stall
count. Two readings would settle the remainder:

1. **Frame ms against the calibration screen's `FRAME LOD OFF`.** The
   calibration measures `voxel_renderer_draw` and nothing else. Any gap between
   the two is non-render time — the fixed-step simulation, streaming, lighting,
   or a save. If the gap is large, the renderer is not the target.
2. **RSS over a session.** 3.5-3.6 MiB was the figure in both device profiles.
   If it climbs steadily, the cause is allocation, not I/O.

If the freeze survives the LOD2 fix, the next thing to instrument is the
**worst single `world_stream_step`** and the **worst single `game_save`**,
because those are the only two places a multi-hundred-millisecond stall can
enter the frame.

## 4. Related, found on the way

`region_store_compact` exists and is called **only from
`tests/test_region_store.c`** — no game code path calls it. Region files grow by
a full record per commit and are never reclaimed during play. That is a
long-session risk rather than a 6-minute one, but it belongs on the list.
