# LOD2 Fase 3 — replacement report (substitute LOD1 range, don't append)

**Date:** 2026-09-27
**Baseline:** LOD1 `FROZEN`; early-handoff ADOPTED as the LOD2 path
(`docs/LOD2_EARLY_HANDOFF_REPORT.md`); fallback verdict: +1…+5 ms vs OFF,
0 LOD1 removed.
**Status:** `LOD2 = NOT ADOPTED` for shipping (no replacement distance wins
net). Replacement flag stays test-only OFF. STOP per the phase rule.

No LOD1 algorithm changed (one flag-gated exit reusing the early
continuation; OFF path identical). No worldgen/shapes/audio change.

---

## 1. Baseline (Fase 1)

Flags confirmed before work: LOD1 occupancy skip / section-entry (FAR) /
post-fog cap / frame-column cache / water resume ON; `lod_enabled` ON;
`lod2_enabled` OFF; early-handoff ON. `build.ps1` ARM exit 0. `src/`
quiet during final measurements (other agent in docs/dist only).

## 2. Current band map (Fase 2)

| Range | Current LOD | Ends at |
|---|---|---|
| near (camera → LOD0 exit) | LOD0 detail | window edge, ~10–40 blocks typical (5×5 chunks = 80) |
| intermediate (exit → ~96) | LOD1 | hit / box edge ±112 / fog-cap 96 (level/descending) / budget (never) |
| distant (gap → ~224) | LOD1-fallback → LOD2 | box edge ±224 / LOD2 cap / miss |
| beyond | fog colour / haze / sky | — |

Measured anchors: LOD1 gap at 136.7 → LOD2 fill at 169.0 (`low` ray);
LOD1 farthest hits 90–124 blocks per scene (`hitmax`: far 95, water 124,
region 111, descending 90). Replacement candidates R = 32 (near LOD1
start), 48 (mid), 64 (near giveup/fog).

## 3. Replacement point & ray state (Fase 3-5)

`lod2_replacement_enabled` (0) + `lod2_replacement_start` (blocks,
default 48). In `cast_lod1_impl`, after the fog-cap check and before the
probe: level/descending rays at `travelled·2 ≥ R` return
`cast_lod2_early(..., d_repl, ...)` with the live travelled distance.
Climbing exempt (skyline, same reason as the cap); cap-first ordering
means SHORT/NORMAL (fog 9/15) never reach R. No camera/dir/DDX rebuild,
no new budget (remaining = 384 − Manhattan, same rule as early).

## 4. Benchmark (Fase 8: OFF/FB/RP round-robin triples, 240x240 FAR)

C=OFF, FB=fallback, RP=replacement. LOD0/LOD1 cells equal OFF↔FB everywhere.

| Scene | R | Frame OFF/FB/RP | RP−FB | RP−OFF | LOD1 OFF→RP | LOD2 FB→RP |
|---|---|---|---|---|---|---|
| far | 32 | 25/26/28 | +2 | +3 | 634,660→27,552 | 77k→670k |
| far | 48 | 25/26/27 | +1 | +2 | 637,081→105,722 | 79k→492k |
| far | 64 | 25/27/28 | +1 | +3 | 637,081→303,706 | 79k→325k |
| high | 32 | 30/31/33 | +2 | +3 | 657,904→31,298 | 86k→691k |
| high | 48 | 30/31/33 | +2 | +3 | 660,698→102,237 | 88k→520k |
| high | 64 | 30/32/32 | 0 | +2 | 660,698→319,036 | 88k→342k |
| water | 32 | 56.5/61/60 | −1 | +3.5 | 802,502→701,540 | 361k→416k |
| water | 48 | 57/61/60 | −1 | +3 | 802,502→710,614 | 361k→402k |
| water | 64 | 57/61/61 | 0 | +4 | 802,502→757,717 | 361k→382k |
| region | 32 | 31/36/35 | −1 | +4 | 639,481→406,150 | 488k→579k |
| region | 48 | 31/36/35 | −1 | +4 | 639,481→461,950 | 488k→559k |
| region | 64 | 31/36/35 | −1 | +4 | 639,481→527,335 | 488k→535k |
| border | 32 | 31/35.5/35 | −0.5 | +4 | 453,591→181,973 | 337k→471k |
| border | 48 | 32/35/35 | 0 | +3 | 453,591→216,391 | 337k→453k |
| border | 64 | 32/36/35.5 | −0.5 | +3.5 | 453,591→324,686 | 337k→400k |
| descending | 32 | 30/31/31 | 0 | +1 | 252,458→127,323 | 62k→126k |
| descending | 48 | 31/31/31 | 0 | 0 | 252,458→176,065 | 62k→100k |
| descending | 64 | 30/31/32 | +1 | +2 | 252,458→228,011 | 62k→75k |
| sky | * | 30–31 = | 0 | +0…1 | unchanged (climbing exempt) | = |

RP−FB ∈ [−2, +2] (noise band, both signs) and RP−OFF ∈ [0, +4] (never
negative) at every R and scene: **no distance produces net benefit.**

## 5. Cells / steps (Fase 8 census)

Replacement removes 100k–600k LOD1 cells and adds 55k–600k LOD2 cells;
total cells fall 2–12% (e.g. far R64: 716k → 656k) yet frames do not —
**an LOD2 cell costs more than the LOD1 cell it replaces.** Mechanism
(measured): LOD1's 16³-cell occupancy skip makes open-sky traversal nearly
free (2.6% of LOD2's 64-block sections are ever empty, so LOD2 walks sky
cell-by-cell), and the Fase-2 fresh-evaluation DDA costs multiplies per
step vs LOD1's accumulated adds. Coarser ≠ cheaper here.

## 6. Frame (Fase 8 verdict)

`C < A` never holds: the closest rows tie (descending R48, sky). The
phase's main question answers NO.

## 7. Visual (Fase 6: A=fallback, C=replacement, `tests/lod2_replace.c`)

In-band (A terrain nearer than R): **0 violations everywhere** (exact).
Misses stay misses: 0 flips. Holes (A-terrain → C-miss/haze): **0 in all
21 scene×R rows** (sampled grid step 4) — every terrain ray still finds
terrain; `kept_same_block` 45–95% (water R64: 276/283), mean |Δdist|
0.1–5.3 blocks (C stops slightly nearer: coarse cells protrude).

Representation churn (expected, different cells): framediff 2.0k–11.7k px,
max channel delta 25–98, mean 5–22 — concentrated past R, shrinking with
larger R (R=64: 2.0k–9.4k px). Sky: 0 px (exempt). No holes, no skyline
breaks, no popping beyond material re-shading; no blur/fade applied.

## 8. Transition (Fase 7)

Direct LOD1→LOD2 cut at R, no cross-fade: no holes (measured §7), no
height jumps beyond one coarse cell (mean |Δdist| ≤ 5.3), no abrupt sky
changes (climbing exempt; misses pinned). Transition-band artifacts are
re-shading only (magnitude §7).

## 9. Memory (Fase 12)

Cache unchanged: `lod2_bytes` 404,576 (cells 401,408), total distant
1,214,664. No new allocation, eviction logic untouched.

## 10. Determinism (Fase 13) / streaming (Fase 14)

Generation untouched (traversal-only flag): `test_lod2` green (3 orders
one hash, evict/reload equal), `test_lod2_save` green (`6b9a511f`).

## 11. Presets (Fase 11) / resolutions (Fase 10)

SHORT/NORMAL: 0 fallback rays, 0 replacement rays (cap-first ordering;
C≡B≡≈A). FAR: full participation (§4). Resolution ladder (far, R=48):
240 +2.0 / 176 +1.5 / 160 +2.0 over OFF — same shape, default untouched.

## 12. ARM (Fase 16)

`build.ps1` ARMv7 exit 0, 0 warnings (final code). No emulator on host:
ARM/DEVICE MEASUREMENT UNAVAILABLE.

## 13. Regression (Fase 15)

Green on final code: `lod2_replace` (21 rows, 0 viol), `lod2_early`
(777k rays), `lod2_image` (12×0px A/B + safety), `lod2_benchmark`,
`test_lod2`, `test_lod2_save`, `test_lod`, `test_renderer` (0 changed),
`test_lod_transition` (467/0). `lod_post_fog_cap`: frozen-baseline status
(`flat` guard, pre-existing). Full `tests/run.ps1`: quiet-window pending
(two agents; `lod2_replace` registered in `run.ps1`+`run.sh`).

## 14. Decision

| Success criterion | State |
|---|---|
| LOD2 substitutes LOD1 work | PASS (−100k…−600k LOD1 cells) |
| frame improves or in budget | **FAIL** (RP−OFF +0…+4 everywhere) |
| LOD1 cells fall significantly | PASS |
| LOD2 cost doesn't explode | PASS (+55k…+600k cells) |
| visual acceptable | MIXED (no holes, exact in-band, but 2–12k re-shaded px) |
| determinism / streaming | PASS |
| no other regressions | PASS |

Per the stop rule (no distance with net benefit): **`LOD2 = NOT ADOPTED`,
PARAR.** No cross-fade work starts. If forced to name the least-bad band:
R=64 (smallest churn, biggest cell delta) — still not adopted.
The durable finding is §5: at 64-block sections LOD2 cannot undercut
LOD1's skipped sky traversal; a future attempt needs finer LOD2 occupancy
or a cheaper per-cell walk, not a different R.

## 15. Next step

None in this direction without a new mechanism (see §5). Recommended close:
quiet-window full suite, device RSS, then freeze LOD2 as documented
prototype (fallback+early) and redirect effort to the differential frame
stages / resolution ladder the LOD1 gate already asks for.

---

`LOD1: FROZEN` · `LOD2: PROTOTYPE (early adopted) / NOT ADOPTED shipping`
