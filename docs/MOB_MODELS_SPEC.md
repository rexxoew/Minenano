# Mob models spec — SUPERSEDED by real 3D (kept as pose/palette reference)

**Status (2026-10-08): implemented as articulated cuboids, not billboards.**
`src/renderer/mob_model.c` builds the pig/sheep/zombie from the part lists
below as real boxes with projection, backface culling, per-face shading and
walk animation; see `docs/MOB3D_COST_REPORT.md` for the cost evidence and
the 12-shot evaluation. This document's 2.5D billboard framing is obsolete —
what survives from it is the per-kind part inventory, the proportions
relative to the collision volumes, and the palette (shading factors are now
top 1.00 / front 0.85 / side 0.60 / bottom 0.45). The preview
(`docs/images/mob-models-preview.png`) remains a silhouette reference only.

## 1. Goal

Replace the floating-plaque read (two flat rects, no legs, no facing, no
animation) with a **complete Minecraft-like silhouette per kind** that reads
at arm's length on the 1.54" 240×240 panel: torso + head + face + legs
(+ arms for the zombie), walk cycle, facing flip, hurt flash. Original
proportions and palette — inspired by the classic boxy voxel look, no copied
assets.

## 2. Constraints (why 2.5D, not true 3D)

- The renderer has **no depth buffer**: mobs are painted after the frame with
  a 2-ray (feet + head) occlusion test. True articulated 3D boxes need
  per-pixel ray-vs-box inside the DDA loop — a renderer phase of its own with
  real cost against the 57–89 ms device frame.
- This spec changes **only the pixels inside the silhouette**: same
  feet-anchored projection, same `0.68` scale factors, same painter far→near,
  same 2-ray occlusion. Occlusion behaviour (§6 of `test_mob_render.c`) is
  unaffected by construction; only the colour-count assertions will need new
  palette entries at implementation time.
- All part sizes are fractions of the body volume in `src/game/mobs.h`
  (`MOB_*_WIDTH/HEIGHT`), so what collides stays what is shown.

## 3. Common rules

- Anchor: feet centre. Total height == kind height, max width == kind width.
- Palette: current flat colours stay as **base** (tests pin them); new tones
  are derived shades (×0.78 dark, ×1.0 base, snout/face accents). Table §5.
- Facing from mob yaw vs camera yaw: `FRONT` (|Δ|<45°), `SIDE`
  (45–135°, mirrored L/R), `BACK` (>135°: face/snout hidden, back-of-head
  shown). Billboard still camera-faces; only the drawn pose changes.
- Walk: 2 frames, legs alternate ±0.06 body-widths (porco/ovelha) / ±0.13
  (zumbi, pernas estreitas precisam de passo maior para ler); period matches
  wander speed. Zombie arms bob ±1 px.
- Hurt: 1-frame full-silhouette overlay `#FFFFFF` while `MOB_AI_HURT`
  (0.4 s exists). Death: existing loot path unchanged.

## 4. Models (units = fraction of body width W / height H, y from feet)

### PIG (0.9 × 0.9, base `#E59AAE` / head `#F2C2CE`)

| part | w | h | y0 | x | colour | notes |
|---|---|---|---|---|---|---|
| torso | 1.00 | 0.45 | 0.25 | centre | base | rounded top row 1 px lighter |
| head | 0.55 | 0.30 | 0.55 | front half (SIDE) / centre (FRONT) | head | 30% top like today, now with face |
| snout | 0.22 | 0.12 | 0.58 | head centre-low | `#C97B8C` | 2 nostril px darker |
| ears | 2× 0.10 | 0.10 | 0.85 | head top L/R | base dark | triangles → 2 px rects at billboard scale |
| legs | 4× 0.16 | 0.25 | 0.00 | ±0.30 W (SIDE: 2 visible) | `#C97B8C` | walk swing ±0.06 |
| eyes | 2 px | — | head mid | ±0.12 W | `#2A2028` | hidden in BACK pose |
| tail | — | — | — | — | — | **omitted**: sub-pixel at 240p, noted not forgotten |

### SHEEP (0.9 × 1.3, wool `#DCDCD2` / face `#8A8A82`)

| part | w | h | y0 | x | colour | notes |
|---|---|---|---|---|---|---|
| wool body | 1.00 | 0.60 | 0.30 | centre | wool | belly strip 2 px `#C4C4B8` |
| wool cap | 0.50 | 0.18 | 1.00 | head top | wool | overhang 1 px each side |
| head | 0.40 | 0.30 | 0.75 | front | face | grey, eyes 2 px `#2A2028` |
| legs | 4× 0.14 | 0.30 | 0.00 | ±0.30 W | `#6E6E66` | walk swing ±0.06 |

### ZOMBIE (0.6 × 1.9, shirt `#567E3E` / skin `#6E9A4E`)

| part | w | h | y0 | x | colour | notes |
|---|---|---|---|---|---|---|
| legs | 2× 0.22 | 0.55 | 0.00 | ±0.14 W | `#3A4A6B` | pants, walk alternate |
| torso | 0.90 | 0.55 | 0.55 | centre | shirt | 1 px darker seam |
| arms | 2× 0.18 | 0.55 | 0.55 | ±0.55 W, raised forward | shirt light `#6A9450` | classic reach pose; bob ±1 px |
| head | 0.55 | 0.35 | 1.10 | centre | skin | eyes 2 px `#7A1A1A` (dark red) |
| BACK | — | — | — | — | — | no face pixels, 1 px neck shadow |

## 5. Palette (additions only — base rows are the pinned test colours)

```text
PIG    base E59AAE  head F2C2CE  dark C97B8C   eyes 2A2028
SHEEP  wool DCDCD2  belly C4C4B8 face 8A8A82   legs 6E6E66  eyes 2A2028
ZOMBIE shirt 567E3E arms 6A9450  skin 6E9A4E   pants 3A4A6B eyes 7A1A1A
HURT   overlay FFFFFF (1 frame)
```

## 6. Preview

`scripts/preview_mob_models.py` renders the spec at billboard scale:
3 rows (pig / sheep / zombie) × 4 poses (FRONT, SIDE-A, SIDE-B, BACK),
each cell feet-anchored on a dark backing like the HUD bars.

Output: `docs/images/mob-models-preview.png` (source grid, 4× zoom for
readability — the in-game read is the 1× silhouette, judged on device).

## 7. Implementation notes (for the future phase, NOT this one)

1. Replace the `body_px`/`head_px` two-rect loop in `draw_mobs` with a
   part-list draw per kind/pose/frame; keep projection + occlusion + painter
   order byte-identical.
2. Cost budget: parts are ~10–14 filled rects per mob × ≤24 mobs — measure
   with `profile_stages` before/after; if >2 ms at 240², cut BACK pose first
   (cheapest to drop, least seen).
3. Update `tests/test_mob_render.c`: keep the 6 occlusion cases, extend the
   palette (`mob_colors` → part colours), keep the depth-order hash case.
4. Re-run `DEVICE_UX_GATE.md` mob-adjacent reads (identification at distance)
   on hardware after implementation.
5. True 3D boxes remain out of scope until a depth-buffer phase is measured
   and approved — this spec is the ceiling until then.
