# LOD2 census — freeze + finer-representation investigation (no code)

**Date:** 2026-09-27
**Rule of this phase:** census before choice; no `src/` change (verified:
only the Fase 2/3 renderer work stands uncommitted; this phase adds no
source edit). The census harness `tests/lod2_census.c` measures only and
is deliberately NOT registered in the suite.
**Status after this phase:** LOD2 work ENDS here (recommendation §7).

---

## 1. Freeze (formal)

- `LOD1 = FROZEN` (baseline + 1 px known debt, untouched).
- `LOD2 early-handoff = ADOPTED internally` (default ON; replaces restart).
- `LOD2 shipping = NOT ADOPTED` (`lod2_enabled` default OFF).
- `R = 64` is an experimental reference (least churn, biggest cell delta),
  not a solution. **No more attempts changing only R.**
- Replacement flag test-only OFF. Cache 7×7 unchanged.

## 2. Question

Replacement proved the bottleneck is structural: an LOD2 cell costs more
than the LOD1 work it replaces (LOD1's 16³ sky skip is nearly free; LOD2's
64-block sections are ~never empty; fresh-eval DDA costs multiplies).
Before writing another implementation: does any occupancy structure exist
that makes LOD2 traversal decisively cheaper?

## 3. How LOD2 spends its walk (analytic, from the code)

Per LOD2 cell: probe = chunk resolution (2 int divisions + window/branch
math) + index math + 2 loads ≈ 60–70% of the step; fresh-eval DDA ≈ 6 flops
+ compares; fog check 1 mul; section-exit triple-division only on jumps
(rare). Levers that keep DDA stepping (exact, no math risk): skip PROBES
(cell still stepped) or jump whole empty boxes (proven pattern, LOD1 §11).
Levers that jump to planes by closed form: killed as a class by the LOD0
column-skip precedent (`LOD0_COLUMN_SKIP_REPORT.md`: 95.5% float
divergence, 0.4% cell divergence → NOT PROVEN / STOP). LOD2 must never
relearn that lesson: no plane jumps, only probe skips and box jumps with
recomputed landings.

## 4. Census (`tests/lod2_census.c`, seed 0x51ed2701)

| Fact | Value |
|---|---|
| volume (3 windows, 1.2M cells) | air 38.9%, solid 60.5%, water 0.6% |
| above-column-max sky (probe-skippable without stepping changes) | **38.9% of cells** |
| solid cells with all 8 LOD1 sub-cells solid | **98.2%** |
| voxel truth inside solid cells (500-cell oracle subsample) | 82.4% solid |
| empty 16³ sections (current flags; aligned) | ~0–2.6% |
| empty 8³ sections (aligned) | **25.6%** |
| empty 4³ sections (aligned) | 31.9% |
| columns seen / mean max / max max | 29,440 / 18.55 / 26 (of 32) |

Notes: an early misaligned sweep reported 0/17/34% — kept in the harness
history, superseded by the aligned nested pass above. All air is above its
column max (LOD1 derivation fills below-surface with stone: no hidden air
pockets, so a max-certificate is sound).

## 5. Options (all keep DDA stepping; none needs new traversal math)

| ID | Structure | Overhead | Pool (measured) | Est. walk saving |
|---|---|---|---|---|
| A | 8³ section flags (8/chunk, +294 B total) | ~0 | ~26% of sections jumpable (512 cells per division-triple) | −15–25% |
| B | per-column max-Y cert (256 B/chunk, +12.5 KiB, +3%) | small | 38.9% cells probe-skippable | −20–30% of probes |
| A+B | both (pools overlap in sky) | +13 KiB | combined | −30–40% LOD2 walk (ceiling est.) |
| C | 8-bit sub-cell mask (+100% cell memory) | 401 KiB | 1.8% partial cells — DEAD, no skipping available | ~0 |
| D | sparser traversal (e.g. half-res distant pass) | — | new representation: out of scope, noted only | unknown |
| E | revert fresh-eval to accumulation | 0 | reopens the 121-px tie family: rejected | negative |

Why B is safe where LOD0's min/max was not: LOD2 derivation is IMMUTABLE
(no edit overlay, derive-once) so certificates never decay — the failure
mode that killed LOD0's never-shrink band (`98.9 cells` retained) cannot
arise. And B skips probes, never cells, so the closed-form-jump killer
does not apply. Generation cost for both: same full scan (finer loop /
column reduction inline), negligible.

## 6. Threshold analysis (why this still closes LOD2)

Replacement needs C < A (OFF): gap to close is +0…+4 ms on 26–75 ms
frames. Ceiling −30–40% of the LOD2 walk ≈ −2–6 ms in replacement scope —
enough to tie or slightly beat OFF on favorable scenes, not decisively,
and only after re-validating texel-level visuals (finer jumps inherit the
1-px-entry family; fog absorbs most, gates decide) plus device numbers.
Expected value: one moderate-complexity build for a marginal, scene-
dependent win, while the LOD1 gate's open items (differential frame
stages, physical-button sheet, device RSS) and the rest of the game wait.

## 7. Decision (recommendation)

**END LOD2 work here.** Freeze as documented prototype
(fallback + early-handoff, shipping OFF, R=64 reference). Do not build A,
B, or D now. Redirect to game completion and RG Nano validation. If LOD
is ever reopened, §5 options A+B are the specified starting point with
the pools above as acceptance thresholds (prove −30% walk on host AND
green visuals AND device delta before any adoption talk).

---

`LOD1: FROZEN` · `LOD2: CLOSED as prototype (early adopted internally, shipping OFF)`
