# Worldgen integrity

The phase asks for proof that generation is a pure function of
`(seed, generator_version, global coordinates)`, that chunk boundaries are seams
rather than walls, that negative coordinates are refused instead of wrapped, and
that the world contains no floating material. It also asks where any floating
material comes from, rather than removing it.

`tests/test_worldgen_integrity.c` is that proof. It runs in `tests/run.sh` and
`tests/run.ps1`.

**Result: every contract holds, and one real defect class was found and located —
but the reported symptom (chunks floating in mid-air, isolated vertical columns)
did not reproduce, and this document says so rather than claiming a fix.**

---

## 1. The pipeline as it actually is

Read from `worldgen.c`, not from intent:

| stage | where | notes |
|---|---|---|
| seed + version gate | `WORLDGEN_WG` (`worldgen.c:11`) | an unknown version is refused, not approximated |
| height | `worldgen_surface_height` (`:99`) | three `fbm2` fields, one continuous shore ramp, clamped to 1..121; **refuses** coordinates outside the finite world |
| biome | `worldgen_biome_at` (`:126`) | separate low-frequency climate fields |
| terrain | `terrain_cell` (`:189`) | bedrock at y=0, water to sea level above the surface, beach/sand by biome, cave carve, ore, then surface/subsurface/stone bands |
| caves | inside `terrain_cell` | two `noise3` octaves, carved only for `1 < y < height-3` |
| ore | `ore_at` (`:172`) + one per-cell coal rule | 3×2×3 patches, depth-thresholded |
| trees | `tree_for_chunk` (`:251`) | one candidate per 16×16 chunk cell |
| structures | `feature_for_cell` (`:340`) | one candidate per 128×128 cell, towers and villages |
| section assembly | `worldgen_generate_section` (`:596`) | terrain first, then canopies, then trunks, then structures in ascending id with a claim map |

Two design facts do the heavy lifting for determinism:

* **Every field is evaluated at global coordinates.** A section never reads a
  neighbour's blocks; it recomputes the same field the neighbour does, so a
  boundary is a seam by construction.
* **Cross-chunk objects are re-derived, not shared.** Trees are collected from
  the 3×3 chunk neighbourhood and each section stamps the parts that fall inside
  itself; structures use the same rule with a claim map. Nothing is carried
  between chunks in memory, so nothing can depend on load order.

The one place where a neighbouring chunk *is* consulted is the tree anchor
collection. That is still a pure function of the seed, which is exactly why the
order test below has to exist rather than be assumed.

## 2. The contracts, and the measured result

| contract | method | result |
|---|---|---|
| Coordinate math is exact, negatives included | `world_chunk_coords` / `world_region_coords` over `[-80, 944]` and `[-8, 62]` | **864 accepted, 160 rejected, every round-trip exact** |
| The oracle describes the shipping generator | every block of every section of 8 chunks vs `worldgen_block_at` | **0 disagreements of 262 144 cells** |
| Generation order does not matter | the same chunk generated after its neighbours in **5 different orders** | **5 orders, 1 hash** (`2322543cc6123781`) |
| Regeneration is idempotent | generate again after other chunks | identical bytes |
| A boundary is not a wall | largest height step at every chunk/region boundary vs the largest step inside a chunk, plus 2 048 blocks either side of x=431/432 against the oracle | **boundary max 17 ≤ interior max 20**; region max 7; 0 oracle mismatches at the seam |
| Unload/reload is byte-identical | load a column, evict it by moving the window 20 chunks away (verified evicted), come back, compare all 32 768 blocks | **identical** |
| Negative coordinates are refused | generator and height field at negative chunk/column | refused with `WORLDGEN_INVALID_COORD`, never wrapped into chunk 0 |
| 54 seeds | oracle vs section on 1–2 chunks per seed, regeneration, floating detector | **0 mismatches** |

## 3. The floating detector, and the reported symptom

The phase describes "chunks appearing in mid-air" and "isolated vertical
columns". Two detectors were built for it:

* **Detail blocks.** A solid block whose block below is air *and* whose four
  lateral neighbours are air is held up by nothing. Overhangs and caves are fine
  — they have a neighbour that carries them — so only the fully detached case
  counts. Each suspect is reported with its material, its y, its column's
  surface height, and whether it is above that surface.
* **Distant cells.** A non-air LOD1 cell whose six cell neighbours are all air
  would draw a block hanging in the sky.

### 3.1 Result

| scan | detached detail blocks | of those, **above** the surface | detached distant cells |
|---|---:|---:|---:|
| seed `0x51ed2701`, 48×48 blocks at (400,400) | 1 | **0** | 0 |
| seed `0x51ed2701`, 48×48 at (8,8) | 0 | 0 | 0 |
| 54 seeds, 16×16 each | 4 | **0** | — |

The single mid-world suspect is at seed `1374496513`, world `(412, 74, 425)`,
material `BLOCK_STONE`, with its column's surface at y=78. It is **four blocks
underground, inside a cave**, and no player can see it from outside.

So: **the reported symptom is not reproducible in the generator.** There are no
detached blocks above the surface, in 54 seeds, and no detached distant cell.
The suite now requires both to stay zero (`ABOVE-SURFACE` and `detached cells`),
so a future change that starts producing sky-towers fails there.

### 3.2 The real defect class: ore stamped without consulting the carve field

The one underground suspect is not a one-off. It has a mechanism, in
`terrain_cell`:

```c
if (1 < gy && gy < height - 3) {
    const float cave = noise3(...) * 0.68f + noise3(...) * 0.32f;
    if (cave > 0.63f) { *out = BLOCK_AIR; return; }        /* carve */
    if ((hash3(gx, gy, gz, ore_salt) % 512u) < 3u) { *out = BLOCK_COAL_ORE; return; }
    const uint8_t ore = ore_at(gx, gy, gz, ore_salt);
    if (ore != BLOCK_AIR) { *out = ore; return; }
}
```

The carve test is evaluated **only at the cell being written**. A coal or ore
block therefore survives wherever its own cell survived, even when the carve
field removed every neighbour around it, and `ore_at` patches 3×2×3 make
clusters of such cells more likely than a single-cell rule would. The result is
ore hanging in a cave void.

This is a real defect, it is **invisible from outside** (it is always below the
surface band, which is why the above-surface count is zero), and it is *not* the
reported symptom. It is recorded here with its cause and **left unfixed**: the
phase's order is to find the stage that created a suspect before changing it, and
the change itself (require a solid neighbourhood before stamping ore, or let the
carve field win) is a gameplay decision about ore abundance that belongs with the
next phase rather than smuggled into an integrity pass.

## 4. What this does and does not prove

**Proven.** The generator is a pure function of `(seed, version, coordinates)`
over 54 seeds; the oracle matches every block of the shipped generator on 262 144
cells; boundaries do not step more than the interior; a column survives
unload/reload byte for byte; negative coordinates are refused.

**Not proven.**

* The reload test exercises the world cache and the generator path. Storage hooks
  (`world_attach_storage`, wired by `save.c` to the region store) are covered by
  `tests/test_region_store.c` and `tests/test_world.c`, not by this file; a
  single test that pushed a column through the region store and compared the
  bytes it got back would close that gap.
* The detector is geometric. It proves no block is unsupported by its six
  neighbours; it does not prove the *silhouette* looks right. That is what
  `tests/sky_probe.c` and the render previews are for.
* 54 seeds at one 16×16 sample each is a wide seed sweep but a narrow spatial
  one. The two 48×48 scans are the deep ones.
* Since the symptom did not reproduce here, its cause is still open, and the
  evidence points away from the generator and towards the layers between the
  generator and the screen — the region store round trip, the window/streaming
  handover, or the LOD1 handoff. That is where the next attempt should look, and
  it should start by capturing the pose a player reported it from.
