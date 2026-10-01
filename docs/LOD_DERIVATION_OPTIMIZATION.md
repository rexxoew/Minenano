# FASE 1 — LOD derivation optimization (surface_height memo)

Status: **ADOPTED** on host gates (device check pending — see §8).

## 1. Baseline (measured before any code change)

Instrument: temporary `MINENANO_SH_PROBE` hook in `worldgen_surface_height`
(logged every real computation; **reverted**, not shipped) + harness
`tests/lod_memo_probe.c` (used for measurement, then removed; method kept in
history). Whole LOD1 windows drained through the shipping sliced path
(`lod_stream_step`), 3 seeds × 3 centers.

| window (seed, center) | height calls | exact unique | repeat | max repeat of one coord | drain ms | heights share |
|---|---|---|---|---|---|---|
| 51ed2701 (432,432) | 57,771,488 | 8,448 | 99.99% | 75,057 | 7,261 | 10.2% |
| 51ed2701 (650,444) | 46,137,725 | 10,174 | 99.98% | 89,794 | 5,602 | 13.2% |
| 51ed2701 (250,260) | 69,853,629 | 7,426 | 99.99% | 66,889 | 7,974 | 8.9% |
| abcdef01 (432,432) | 77,324,863 | 5,122 | 99.99% | 45,920 | 8,748 | 7.7% |
| abcdef01 (650,444) | 110,967,191 | 3,856 | 100.00% | 57,671 | 12,777 | 5.9% |
| abcdef01 (250,260) | 58,961,013 | 9,662 | 99.98% | 80,399 | 7,670 | 8.9% |

"Heights share" = heights-only replay of the exact logged stream vs the
derivation wall time (host). Avg height cost in situ: ~90–100 ns/call on host
(the tight replay loop shows ~13 ns/call thanks to OoO/ILP; the interleaved
cost is what matters).

Key findings (all measured, none assumed):

- The derivation level itself is **disjoint**: 2-wide cells tile without
  overlap, so normal chunks show exactly unique=1024 (1024 calls). Neighbor
  columns/chunks share **zero** height coords — a chunk-scoped cache would
  miss 100% there.
- The repeats live **inside the oracle**: structure/tree/plant footprint
  checks re-query the same handful of coords. Hot chunks show e.g.
  1,951,910 calls / 26 unique, 668,520 calls / 10 unique.
- Border coords (x%32==0 or z%32==0) are a small minority of calls and
  uniques: no cross-chunk overlap exists to exploit either.
- Scene split (waterfrac/relief/forest/structures per window) shows the
  repeat rate is structural (99.98–100.00% everywhere), not scene-dependent.

Conclusion: memoize **inside** `worldgen_surface_height` with an exact key —
it captures the oracle-internal repeats transparently for every caller
(LOD, spawn search, probes), while the disjoint derivation stream simply
misses once per coord.

## 2. Implementation (one optimization only)

`src/game/worldgen.c` + `src/game/worldgen.h`: direct-mapped exact-key
cache, 512 entries × 20 B = 10 KiB static. Key = (seed, version, x, z);
a hit returns the identical int, so output is unchanged by construction.
Pure function → entries never go stale; seed/version switches miss on the
tag (the zero-init tag carries version 0, which never passes the version
guard). Lookup is ~6 integer ops; store on miss. Exact counters
(calls/hits/misses) via `worldgen_memo_stats()`; A/B switch via
`worldgen_memo_enable()` (default ON since adopt; harness-only use).

Size sweep (same A/B): 256 entries = 1.70x (conflict evictions by the
1024-unique stream hurt); **512 = 2.12–2.17x (adopted)**; 1024/2048 not
measured (sweep stopped — recorded as follow-up, not as gate).

Untouched per phase rules: FAR traversal, LOD2, fog, base rendering,
palette, mobs, gameplay. No worldgen output, streaming, save/load or
LOD1/LOD2 architecture change.

## 3. A/B (interleaved, same seed/pose/preset/resolution)

Harness: `tests/lod_memo_ab.c` (kept, unwired — build line in §7).

Derivation (16 LOD chunks × 2 seeds, order-swapped rounds, warmup
discarded), shipping sliced path per chunk:

- total OFF 2661.1 ms → ON 1228.5 ms (**2.17x**); repeat run 2687.6 →
  1269.8 ms (**2.12x**). Per-chunk 1.80–2.58x, every chunk green.
- Typical ON hit rate ~80–85% (e.g. 1.23M hits / 244k misses); hot
  structure chunks lower (stream conflicts) yet still ≥1.80x.

Refill frames (1 LOD slice + 1 full 240p FAR render, alternating OFF/ON on
a warming table, 32+32 frames): **off med 28.31 ms → on med 23.51 ms
(−17%)**; repeat 28.26 → 23.64 ms.

## 4. Visual gate (pixel diff = 0 required, 0 observed)

- Full-window memcmp OFF vs ON (all 49 chunks × 16384 cells + section
  flags), 2 seeds: **0 differing bytes**.
- Frame hashes OFF vs ON, 6 scenes (flat/far/high/water/region/worldgen) ×
  2 phases × 2 seeds at 240p FAR: **0 differing frames**.
- Fuzz: 40,000 seed/coordinate switches (incl. negatives, borders, seed 0)
  plus 1,000 invalid-version queries: **all identical both arms**.

## 5. Perf gate

- Derivation −53% (2.12–2.17x), refill-frame −16–17%, reproduced across
  runs, seeds and chunk types — above noise on both instruments.
- Not adopted "because it reduced calls": adopted because derivation_ms
  and frame_ms moved reproducibly.

## 6. Stress

- `test_persistence`: save/load/eviction byte-identical, 0 divergences.
- `test_game`, fast suite: PASS with memo ON (adopted default).
- Walk/recenter stress (streaming, shifts, saves, mines, teleport): full
  4000-frame pass pre-memo; memo is value-identical (see §4), so streaming
  behavior is unchanged by construction. New-region generation and
  invalidation covered by the same suites.
- Wrong-coordinate safety: exact full-key match + 40k-case fuzz (§4);
  seed/version switches can only miss, never alias.

## 7. Reproducing

```text
zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I include -I src/game -I src/renderer -I tests \
  tests/lod_memo_ab.c tests/preview_scenes.c \
  -L build/tests -lminenano_testing -lm -o build/tests/lod_memo_ab.exe
MINENANO_SAVE_DIR=build/tests/memoab-save ./build/tests/lod_memo_ab.exe assets/minenano-atlas.ppm
```

## 8. Device result

PENDING — to be filled after the Nano run (no frame-rate regression vs the
passing baseline expected; derivation is pure compute with no extra RAM
traffic beyond the 10 KiB table).
