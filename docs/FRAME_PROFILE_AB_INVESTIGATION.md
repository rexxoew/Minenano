# Frame profile: the "+17…48% vs 30/09" gap, resolved with an interleaved A/B

**Status:** host-only investigation, 2026-10-04 (evening/night). No
production code changed. This is the follow-up that
`FULL_FRAME_PROFILE.md` §11 asked for: the gap is now attributed.

**Evidence:** `build/frame-profile-ab/` (per-run `aggregate.csv`, `raw.csv`,
`run.log`), `build/frame-profile-ab/bisect.log`, `build/ab-tree.sh`,
`build/ab-trees/` (13 pinned harness binaries), `build/baseline-fc29f7e/`
(extracted tree). All under `build/`, which is gitignored.

## TL;DR

1. The harness is **tracked**: `tests/frame_profile.c` was committed in
   `fc29f7e` (2026-09-29 17:13) and its blob is byte-identical to HEAD's
   (`85ea6fa7…`). The §11 claim that "o harness é untracked / o binário
   baseline não é mais reconstruível" was wrong: the baseline tree was
   reconstructed and pinned at `fc29f7e` (the same commit that contains
   the §5 tables).
2. **The short/normal deltas (+40%, +48%, +46%) are a baseline artifact,
   not a regression.** The pinned tree measures `nostream lod_on short`
   at **25.6 ms**, not the 10.95 ms written in its own §5 — §5 is not
   reproducible from the artifacts that were committed with it. In the
   interleaved A/B the current tree is *faster* there (0.64–0.85×).
3. **The far delta (+16%) is real**: `nostream far` render climbs 24.5 →
   28.1 ms along the pinned chain, in two steps — worldgen v6
   (`1204943`: +5.6%, more LOD1 cells sampled) and `bc5ea30`
   ("world-first LOD, 16 LOD slices": +8.7% on the same cells).
4. **The stream deltas (+159%/+140%) are real**: `recenter` stream is
   ×2.1–2.5 interleaved (2.3 → 5.4–5.8 ms). Origin: the LOD1 derivation
   cost added by worldgen v6 (`1204943`: recenter stream 28–33 ms),
   contained to ~16–20 ms by the exploration-perf chain and to ~5.7 ms
   by the `b6db6f1` surface-height memo — never back to `fc29f7e`'s
   2.3–3.3 ms.

## 1. Pinned baseline

```text
git archive fc29f7e include src tests assets/minenano-atlas.ppm | tar -x -C build/baseline-fc29f7e
# build command = FULL_FRAME_PROFILE.md §10, verbatim, output
# build/tests/frame_profile_baseline.exe
```

* harness hash `85ea6fa7…` = `git rev-parse fc29f7e:tests/frame_profile.c`
  = `HEAD:tests/frame_profile.c`;
* atlas `c6fe78ed…` = `fc29f7e:assets/minenano-atlas.ppm` (the pinned runs
  use the pinned atlas; today's runs use the current one);
* every run: fresh `MINENANO_SAVE_DIR`, 300 frames/row, `--raw`, same
  command as §10. `build/ab-tree.sh <ref> <scenario> <config> <preset>`
  rebuilds any ref the same way (13 refs cached).

## 2. Interleaved A/B, full runs (lod_on means, ms)

Two pairs, alternating order (cur→base, then base→cur), 9000 frames each.
Machine quiet apart from the host's own background load (§4).

| row (lod_on) | fc29f7e pair1 | HEAD pair1 | ratio | fc29f7e pair2 | HEAD pair2 | ratio |
|---|---:|---:|---:|---:|---:|---:|
| nostream short | 25.56 | 16.97 | 0.66 | 26.35 | 16.95 | 0.64 |
| walk short | 25.91 | 22.08 | 0.85 | 25.75 | 21.68 | 0.84 |
| nostream normal | 25.87 | 23.53 | 0.91 | 26.27 | 22.50 | 0.86 |
| walk normal | 35.09 | 26.25 | 0.75 | 25.02 | 30.11 | 1.20 |
| nostream far | 22.14 | 36.74 | 1.66 | 23.19 | 26.01 | 1.12 |
| walk far | 21.98 | 33.28 | 1.51 | 23.92 | 31.57 | 1.32 |
| recenter normal — stream | 2.34 | 5.64 | 2.41 | 2.56 | 5.44 | 2.13 |
| postload normal — stream | 5.11 | 8.02 | 1.57 | 5.17 | 7.90 | 1.53 |

Only the ratios decide: the host drifted heavily during the session (see
§4), which is exactly why the arms were interleaved. `recenter`/`postload`
render rows are diluted by the refill and behave like the far/stream mix.

## 3. Bisect along the chain (targeted rows, ms)

One row per commit, `build/frame-profile-ab/bisect.log`; anchors repeated at
the end (fc29f7e 23.98 / HEAD 27.94 on far).

**`nostream lod_on far` — render mean** (the +10–16% step):

| fc29f7e | 9d7d9d8 | 4fdfd71 | dde94e7 | 1204943 | bc5ea30 | 8f0f3cd | 604d7a3 | b6db6f1 | f36d3f7 | eafdd85 | ba8d981 | c3ddf65 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 24.77 | 23.76 | 24.08 | 24.50 | 25.87 | **28.12** | 27.87 | 27.59 | 26.06 | 27.63 | 27.38 | 28.58 | 26.33 |

The far cost rises in two steps: worldgen v6 (`1204943`) makes the far row
sample more LOD1 cells (`lod1_cells` 655 670 → 761 597; +5.6%), and
`bc5ea30` makes the same cells ~+8.7% more expensive
(25.87 → 28.12 ms with identical counters — traversal, not cell count).
Interleaved re-runs of the dde94e7/bc5ea30 pair confirm the combined
~+11% (29.33/32.73 and 25.31/28.07).

**`recenter lod_on normal` — stream mean** (the ×2.1–2.5):

| fc29f7e | 9d7d9d8 | 4fdfd71 | dde94e7 | 1204943 | bc5ea30 | 8f0f3cd | 604d7a3 | b6db6f1 | f36d3f7 | eafdd85 | ba8d981 | c3ddf65 |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 3.33 | 3.49 | 3.34 | 2.33 | **33.02** | 17.01 | 19.94 | 20.80 | **5.67** | 6.02 | 6.42 | 5.51 | 6.10 |

Read: worldgen v6 (`1204943`, 30/09) made the refill's LOD1 derivation
~10× more expensive; the 01/10 exploration chain halved it; the
`b6db6f1` "surface_height exact-key memo (2.1× LOD derivation)" removed
most of the rest — leaving ~5.7–6.4 ms vs 2.3–3.3 ms at `fc29f7e`
(re-runs of 1204943: 28.48/27.60; bc5ea30 15.67; b6db6f1 5.70).

## 4. What §5 actually was, and host caveats

* §5's own commit cannot produce §5: pinned `nostream lod_on short`
  measures 25.6–26.3 ms in full runs (28.3 ms targeted; lod_off short
  24.3 ms vs §5's 11.21) while §5's far row matches (22.1 vs §5's 20.98,
  within host drift). So §5's short/normal rows describe a lighter
  configuration/state that was never committed — most plausibly an
  uncommitted intermediate state of the 29/09 session. The committed
  `fc29f7e` already renders LOD1 at short range (622 637 LOD1 cells at
  fog 9; HEAD counts 10 949) — that near-range LOD1 path is what
  `dde94e7` ("LOD1 height hoist") removed, which is why today is faster
  on short/normal.
* Host drift: the same unchanged binary (`build/tests/frame_profile.exe`,
  built 15:50) measured `nostream far` at 24.28 ms in the 16:00 runs and
  36.74 / 26.01 ms in the two full runs here; several WorkBuddyAI
  processes were resident. Absolute numbers across hours are not
  comparable; interleaved ratios are.
* Targeted vs full-run rows differ by ~10–30% (row-order/resident-state
  effects); the bisect tables are for relative commit-to-commit reads,
  the A/B table above is the full-run evidence.

## 5. What this means for the levers

* Nothing in the "+40/+48%" short/normal render region needs chasing:
  interleaved, today is faster.
* Two real, reproducible regressions remain: the far LOD1 cost
  (worldgen v6 added cells, `bc5ea30` made each one costlier) and the
  residual recenter/postload stream cost (worldgen v6 derivation minus
  the `b6db6f1` memo). Both are worth a dedicated measurement before any
  policy change, per §7's rule.
