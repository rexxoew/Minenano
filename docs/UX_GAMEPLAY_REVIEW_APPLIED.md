# UX / gameplay review — what was applied (2026-09-29)

This is the record for the change set that followed `docs/REVIEW_2026-09-29.md`.
It says what changed, what deliberately did not, what was measured, and what was
refused. Everything below is either **CÓDIGO** (verifiable by reading the named
file:line), **MEDIDO** (produced by a command reproduced here), or **RECUSADO**
(a decision with its reason). There is no fourth category.

**Scope note.** `src/main.c`'s frame loop was not modified. The substep
streaming question was answered by a diagnostic A/B only (§8 below).

---

## 1. `CALIBRATE` is not a game feature

**Decision:** there is no calibration screen, button, menu entry, `Game` state,
enum, dead macro or user flow. The game exposes exactly one device instrument:
`START` → `PERF OVERLAY`.

**CÓDIGO — removed:**

| What | Where |
|---|---|
| the screen and its formatter (`draw_calibration`, `format_per_unit`) | `src/renderer/voxel_renderer.c` |
| the dispatch that reached it (`if (game->calibrating)`) | `src/renderer/voxel_renderer.c` |
| `uint8_t calibrating;` and `Calib calib;` | `src/game/game.h` |
| `#include "calib.h"` from the game's header | `src/game/game.h` |
| the dead macro `CALIB_FRAME_BUDGET_NS` and its stale comment | `src/main.c` |
| `calib_frame_probe.calibrating = 0;` (a field that no longer exists) | `src/renderer/voxel_renderer.c` |
| `src/game/calib.c` from the ARM source lists | `build.ps1`, `scripts/build.sh` |

**CÓDIGO — kept on purpose.** `src/game/calib.c`, `src/game/calib.h`, the
renderer's `voxel_renderer_calibrate_*` stages and `tests/test_calib.c` all
remain. They are the harness that produced the device profile, five host audit
tools still call the renderer stages, and the module is still built and run by
the host suite. What they are not is reachable from a game session. The
comments in `voxel_renderer.h`, `voxel_renderer.c`, `game.h` and `game.c` now
say "harness only" instead of describing a screen.

**MEDIDO — the ARM source-list change has no size effect, and this was
corrected mid-review.** Compiling the same source list with and without
`src/game/calib.c` produces **byte-identical** binaries: the linker already
dead-strips the module when nothing references it.

```text
withcalib.elf   file 246404 bytes   bss 368516 bytes
nocalib.elf     file 246404 bytes   bss 368516 bytes
```

So excluding `calib.c` is a **clarity** change — the game's build no longer
lists a module the game does not use — and not a size one. The comments in
`build.ps1` and `scripts/build.sh` say exactly that; an earlier draft of them
claimed a ~128 KiB saving, which this measurement disproved.

**The whole change set** moves the ARM binary from 246,404 to 243,636 bytes.
The `.bss` measurement that went with it was not conclusive (the summed
`PT_LOAD` memory size came out the same on both sides), so **no memory claim is
made either way** — the honest statement is that the ARM binary is 2,768 bytes
smaller and that excluding `calib.c` specifically changes nothing.

**Docs corrected** so none presents the screen as available: the status block
and §1 of `docs/NANO_PERFORMANCE_PROFILE.md` (including the re-measure
procedure), instrument 2 of `docs/NANO_MEMORY.md` §5, step 2 of
`docs/FPS_OPPORTUNITIES.md` §4, and the Status paragraph of `docs/TESTING.md`.
The dated audit reports that record the screen as the provenance of an existing
measurement were **left alone** — they are evidence, and they describe a past
run rather than an available feature.

---

## 2. Health HUD — health only, no hunger

**CÓDIGO.** `draw_heart` / `draw_health` in `src/renderer/voxel_renderer.c`,
called from `draw_hotbar`. Ten 7×6 hearts with a one-pixel gap, centred above
the hotbar on a dark backing bar: full, half (the left half of the glyph) and
empty, plus one highlight pixel so a full row reads as hearts at this size.
`game->health` (0..`MAX_PLAYER_HEALTH`) is the only input.

**CÓDIGO — there is no hunger bar.** No food meter, no stamina, no thirst. The
`food` field still gates regeneration in `survival_tick` (`src/game/game.c`) and
is deliberately **not** drawn. No health rule was changed: this is display only.

The two labels that already occupied the strip above the hotbar (equipped tool,
selected block name) moved up by 16 px so the three do not overlap; the strip is
now tool at `top-46`, block name at `top-30`, hearts at `top-12`, hotbar at
`top`.

**MEDIDO — visual evidence** (before | after, same camera, same world):

| Scene | What it shows |
|---|---|
| `sbs-health` | full health: ten full hearts |
| `sbs-health-hurt` | `health = 13`: six full, one half, three empty |
| `sbs-health-low` | `health = 3`: one full, one half, eight empty |

Captured with `tests/render_preview.c -Overlay health|health-hurt|health-low`
(the three scenes were added for this gate). Death and respawn set health back
to `MAX_PLAYER_HEALTH` in `game_damage`, so the full row is also the
post-respawn state; the existing regeneration path is unchanged.

---

## 3. Refusal toasts are visible with a panel open

**CÓDIGO.** The world HUD drew the status line; the panel branches did not. The
panels are exactly the screens that raise refusals — a hotbar pin with no stock,
a recipe with no materials, a furnace slot with nothing to move — so the timer
ran down while the message was covered, and the action looked like nothing
happened.

The fix gives the message the **panel's own reserved hint line** while it is
live: `draw_inventory_screen` (which serves the inventory, the items pane and
the craft pane) and `draw_furnace` draw `game_status_text()` at scale 2 in the
hint's place when `status_message != STATUS_NONE`, and the hint otherwise. That
band is already reserved and clear of content, so nothing is covered and no
panel geometry changes. The pause menu is excluded because it draws the same
message in its own header.

**MEDIDO — visual evidence:**

| Scene | Before | After |
|---|---|---|
| `sbs-furnace-refused` | hint only | `NEED MATERIALS` in the hint band |
| `sbs-inventory-refused` | hint only | `NO BLOCKS LEFT` in the hint band |
| `sbs-craft-refused` | hint only | `NEED MATERIALS` in the hint band |

No action's semantics changed; only whether its answer is drawn.

---

## 4. Furnace labels

**CÓDIGO.** The panel resolved a slot id through a short list of block ids and
then a chain of ternaries whose final `else` was `"GOLD"`. Sand, cobblestone,
glass and stone are all legal furnace ids that were not in that list, so the
player was told their sand was gold.

The label now lives in `src/game/game.c` as `game_furnace_slot_label(slot, id)`
plus `game_item_name(item)`, because the label **cannot** be a function of the
id alone: the three slots read overlapping id vocabularies —
`BLOCK_PLANKS` and `ITEM_STICK` are both 6; `BLOCK_WOOD` and `ITEM_IRON_INGOT`
are both 4. Each slot resolves its id in its own vocabulary, taken from the
logic that consumes it (`furnace_input_valid`, `furnace_fuel_ticks`, the smelt
switch in `furnace_tick`), and an id a slot cannot hold gets **no** label rather
than a wrong one: the panel then shows the count alone, because that state is a
programming error and not something the player can reach. (A `?` placeholder
was the first attempt and was wrong — there is no `?` glyph in the bitmap font,
so it silently rendered as a space.) No recipe, fuel or furnace logic changed.

**MEDIDO — visual evidence** (`sbs-furnace-sand`): before reads
`GOLD 05 / COAL 12 / GOLD 02`, after reads `SAND 05 / COAL 12 / GLASS 02`.

**MEDIDO — regression test.** `tests/test_furnace_labels.c`, wired into
`tests/run.ps1`. It pins every legal id per slot, the four that used to
collide, the same number meaning different items in different slots, and the
no-catch-all property (an id a slot cannot hold returns empty, never a name).

```text
all furnace label checks passed successfully!
```

---

## 5. Font documentation and the pause-menu layout

**CÓDIGO — the font is 3×5, not 5×7.** `glyph_for`/`draw_text`
(`src/renderer/voxel_renderer.c`) draw a 3 px wide by 5 px tall glyph in a 4 px
advance. Four places said "5x7": `src/game/game.h` (the status enum comment),
`src/game/worldgen.h` (the biome-name comment), and two comments in
`src/renderer/voxel_renderer.c`. All four now state the real metrics.
`docs/CONTROLS.md` §6.5 carries the arithmetic: 0.163 mm per pixel on the
handheld, so scale 1 is 0.49 × 0.81 mm and scale 2 is 0.98 × 1.63 mm.

**CÓDIGO — the pause menu fits.** `draw_menu` derived its height from a fixed
15 px row pitch, so fourteen rows made the panel **250 px tall on a 240 px
display**: `top` came out negative and the top and bottom borders were drawn
off-screen and clipped. The pitch is now derived from the screen height with a
cap that preserves the previous spacing on a taller screen:

```text
row_height   = (240 - 8 - 26 - 14) / 14 = 13
panel_height = 26 + 14 * 13 + 14        = 222
top          = (240 - 222) / 2          = 9      -> the panel spans 9..231
```

The glyph size is unchanged; only the padding between rows moved. **MEDIDO —
visual evidence** (`sbs-pause`): before has no top or bottom border, after has a
complete frame with every row and the hint line inside it.

**CÓDIGO — the furnace body was promoted to scale 2.** It was the smallest text
in the game (3×5 px, half a millimetre wide) while the decorative `FURNACE`
title above it was twice the size: the hierarchy was inverted on the one screen
whose entire content is three labels and three counts. It fits — the panel is
210 px wide, the widest label (`OUTPUT`) is 48 px from x=31, and the widest value
(`COBBLESTONE 64`) is 112 px right-aligned to x=209, so they cannot meet. Visible
in `sbs-furnace-sand` and `sbs-furnace-refused`.

**Reviewed and left at scale 1, with the reason.** The inventory tab labels
(their bar is 15 px tall; promoting them needs a taller bar and would shift the
whole content area), the material list, and the per-pane control hints. The
hints cannot be promoted at all: the longest is 45 characters, which is 360 px
at scale 2 against a 240 px screen, so the constraint is the screen width and
not a choice. `docs/CONTROLS.md` records the measurement.

---

## 6. Stale shapes documentation

**CÓDIGO — corrected in `docs/LIMITATIONS.md`.** The bullet opened by saying
slabs and stairs "still draw on the full-cube cell boundary (no displaced
geometry)", which reads as "shapes are not implemented", and then contradicted
itself in the next sentence. Its three line references were also stale. The
bullet now lists the four shipping call sites with current line numbers — the
per-cell ray-vs-box test in the detailed DDA (`voxel_renderer.c:3432-3436`,
helper `hit_shape_box` at `:2100-2117`), targeting (`game_ray_target`,
`game.c:2203-2214`), the collision sweep (`block_volume_y`, `game.c:1200-1224`
and `clear_player_at`, `game.c:1269-1300`), and texturing (`face_uv_box`,
`voxel_renderer.c:2055`, called from `:4740`) — and states the real gap: only the
*drawn* geometry is missing, not the hit geometry.

`docs/CHANGELOG.md`'s B2 entry said "Ainda não está ligado" in the present
tense; it now carries a note that `0df21c4` superseded it, pointing at
`LIMITATIONS.md` for the current state. The dated audit reports were left alone.

No partial geometry was implemented.

---

## 7. Face lighting — fixed top / side / bottom contrast

**CÓDIGO.** `shade_hit` now multiplies the per-frame face-light table by a fixed
orientation factor:

```c
static const float face_shade[3][3] = {
    {0.68f, 0.68f, 0.68f},   /* axis 0 (X): both faces are sides */
    {1.00f, 0.84f, 0.52f},   /* axis 1 (Y): -1 top, 0 neutral, +1 bottom */
    {0.84f, 0.84f, 0.84f}    /* axis 2 (Z): both faces are sides */
};
```

The factor is applied **at the read site in the renderer**, not baked into
`voxel_sky_prepare`, so `src/renderer/sky.c` is untouched and nothing about the
sky changes. Without it the ambient term is the same number for a top face and
for an underside that faces nothing — 0.82 at noon — so a block's bottom was
exactly as bright as an unlit side, and at noon the sun term also blew the top
past 1.0, which `shade()` clamps, leaving the top flat white while the sides
carried all the texture. The spread is 1.92x top to bottom, close to the
reference 2x. Cost: one table lookup and one multiply per shaded pixel from a
3×3 constant table indexed by the face the DDA already produced. No geometry,
DDA, hit detection, UV or sky change.

**MEDIDO — the gate.** `tests/shade_gate.c`, wired into `tests/run.ps1`. It
draws 14 poses (terrain near and far, horizon with and without the distant
level, open sky day and night, looking down, dusk/noon/midnight, wide, short,
the staged sea, and the staged grass view) and per pixel compares the **landing
map** (block id, distance, cell and struck face — the hit decision) and the
**source map** (MISS / LOD0 / LOD1 / HAZE / WATER — the path) against the
previous build, plus hashes over only the sky pixels and only the haze pixels.
It also asserts the invariants that make those hashes mean something, and that
the renderer is deterministic.

Run against `HEAD` and against this change set, same atlas, same seed:

| Column | Result over all 14 poses |
|---|---|
| `land` (hit block, cell, distance, **face**) | **identical** |
| `src` (per-pixel path, incl. water coverage 4,649 px) | **identical** |
| `sky` (hash over MISS pixels only) | **identical** |
| `haze` (hash over HAZE pixels only) | **identical** |
| `frame` | differs on 11 of 14 |

The three poses whose frame is unchanged are the two pure-sky views (no world
face is visible, so there is nothing to shade) and `short` (the fog saturates
before the shading term matters, so the pixel is the fog colour either way).
Both are self-consistency checks rather than gaps.

**One caveat about reading the gate's output.** The printed hashes are meant for
comparing two *builds*, and only when the gate is run standalone with the same
invocation. Two of its poses come from `tests/preview_scenes.c`, which places
its own camera by searching outward from wherever the camera currently is, so
the `water` pose lands on a different sea depending on what ran before it. That
is why the water row inside `tests/run.ps1` prints different numbers from the
standalone run above — the scene is deterministic given its sequence, which is
what the gate's own determinism check asserts, but it is not sequence-
independent. Compare like with like.

**MEDIDO — per-scene pixel deltas** (before vs after, HUD off):

```text
faces     26.3% of pixels changed  max delta 19  mean over changed  9.56
overlook  23.1%                    max delta 27  mean over changed 12.44
water     33.6%                    max delta 17  mean over changed  4.77
grass     17.6%                    max delta 12  mean over changed  4.60
sky        0.0%                    max delta  0
mining     0.0%                    max delta  0
```

`sky` at 0.0% is the no-sky-regression evidence. `mining` at 0.0% is a staged
view of a flat platform seen from above — every visible face is a top face,
whose factor is 1.00 — so a scene with no side or bottom faces is untouched
exactly as the design predicts.

**MEDIDO — visual evidence:** `sbs-faces`, `sbs-overlook`, `sbs-grass`,
`sbs-water`, `sbs-sky`.

---

## 8. Substep streaming — diagnosed, NOT changed

**RECUSADO — the fix was not applied, and the diagnostic says it should not be.**

`src/main.c` runs up to `MAX_SUBSTEPS = 5` simulation steps per frame and calls
`game_load_progress()` once per step, so a slow frame asks for more streaming
work than a fast one: the budget is proportional to the frame time. The
hypothesis was that moving the call outside the loop (one unit per frame) would
reduce stalls.

`tests/substep_stream_ab.c` answers it without touching `src/main.c`. It
replicates the loop's shape — the same accumulator, the same substep cap, the
same remainder path — and runs both policies over the same world and the same
walk. The streaming is **measured** (every `game_load_progress` is timed for
real, on the shipping world and generator); the render cost per frame is
**simulated** from the device's own measured `FRAME LOD OFF` figure (67.04 ms)
so the loop runs in the device's regime, and other values were swept to check
robustness.

```text
BOOT (until the window is resident)
render 33 ms   A ready after  96 frames /  4.52 s   B ready after 226 frames /  8.83 s
render 50 ms   A ready after  68 frames /  4.74 s   B ready after 226 frames / 12.57 s
render 67 ms   A ready after  54 frames /  4.96 s   B ready after 226 frames / 16.44 s
render 100 ms  A ready after  46 frames /  5.91 s   B ready after 226 frames / 23.88 s

WALK (3000 frames holding forward, the window has to shift)
render 33 ms   A blocked 0.0%   B blocked 0.0%
render 50 ms   A blocked 0.0%   B blocked 0.0%
render 67 ms   A blocked 0.0%   B blocked 0.0%
render 100 ms  A blocked 0.0%   B blocked 0.0%
```

`blocked` is the frame counter the player feels: `game_update` sets
`loading_window` and refuses to move the player when the leading column is not
ready.

**Conclusion.** The change **does not remove a gameplay stall** — during walking
both policies block the player 0.0% of frames at every render cost tested — and
it makes the window **2.0x to 4.0x slower to become resident** (the documented
~6 s boot would become ~12-24 s). Its only benefit is a smaller frame-time tail
during boot (p95 201 → 98 ms at 67 ms), and boot is behind a loading screen
where a hitch is invisible; during the walk its p99 is *worse* (82 vs 68 ms at
67 ms). In other words it **delays filling the window** rather than reducing
stalls. `src/main.c` is unchanged.

**The diagnostic is now a permanent gate.** `tests/substep_stream_ab.c` ends
with a verdict instead of leaving the answer to a reader: it checks both
premises the refusal rests on — the one-unit-per-frame policy must not block
the player less than the shipping one during the walk, and the shipping policy
must make the window resident in strictly fewer frames — and exits 1, printing
`substep streaming gate: FAIL` plus the premise that broke, if either stops
holding. Both arms must also have reached readiness, so a boot that hangs
cannot pass by comparing two zeroes. `tests/run.ps1` runs it in both tiers and
a non-zero exit fails the suite; `tests/run.sh` does the same on Linux. The
whole A/B is ~4 s at the default device frame cost, so both tiers run the full
3.000-frame walk. Reproduce with:

```text
zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -I include -I src/game \
    tests/substep_stream_ab.c src/game/shapes.c src/game/game.c \
    src/game/save.c src/game/world.c src/game/region_store.c \
    src/game/worldgen.c src/game/lod.c src/game/lod2.c -lm \
    -o build/tests/substep_stream_ab.exe
MINENANO_SAVE_DIR=/tmp/ab-save ./build/tests/substep_stream_ab.exe [render_ns]
```

At the default 67,04 ms frame cost the gate reports
`substep streaming gate: PASS (ready A=46 B=226 frames; walk blocked A=0 B=0
frames)` — the same asymmetry §8 measured, now enforced by the suite.

---

## 9. What was deliberately NOT done

| Refused | Reason |
|---|---|
| moving `game_load_progress` out of the substep loop | §8: measured to delay the window 2-4x and to remove no stall |
| any hunger, stamina or thirst display | §2: health only |
| a `CALIBRATE` button, screen or flow | §1: it is not a game feature |
| restoring `game->calibrating` | §1 |
| deleting `calib.c`, `calib.h`, `test_calib.c` or the renderer's measurement stages | they are the harness that produced the device profile and five audit tools use the stages; the task is that `CALIBRATE` is not a *game feature* |
| deleting the dated benchmark/profile docs that mention CALIBRATE | they are the performance evidence |
| partial (displaced) block geometry | §6 is documentation only |
| a new font, or a redrawn one | §5: fix the docs and the layout, do not redesign the font |
| promoting the inventory tab labels and the pane hints to scale 2 | §5: the tab bar is 15 px and the longest hint is 360 px at scale 2 against a 240 px screen |
| touching the DDA, occupancy cache, feature cache, column-range skip, LOD1, LOD2, sky, resolution, render distance, worldgen, persistence or the save format | §9 |
| touching `src/main.c`'s frame loop | §8 |
| a memory-savings claim for excluding `calib.c` | measured: byte-identical binaries |

---

## 10. Tests and files

**Suite.** `tests/run.ps1` end to end (game logic, world/cache/streaming, region
store, worldgen, collision, sky, lighting, cave lighting, shapes, crafting,
recipe catalog, hotbar, plant targeting, renderer smoke, the two new gates, the
input/menu integration tests, the Python atlas checks and the ARM-adjacent
tools). Two additions were wired in: `test_furnace_labels` and `shade_gate`.

**A pre-existing failure had to be fixed to get the suite to run at all.**
`tests/test_worldgen.c:232` asserted `a[i].type <= FEATURE_RUIN`, but
`FEATURE_RUIN` was only the last member of the `FEATURE_*` enum when that line
was written; the species appended after it (`WELL`, `DOCK`, `CAIRN`, `CAMP`,
`SWAMP_HUT`, `ARCH`, `STALL`, `LIGHTHOUSE`, `OASIS`) all fail the check. The
test aborts the suite, so everything after it never ran. **This is not caused by
this change set** — it was verified to fail identically on `HEAD`, and
`src/game/worldgen.c` and `tests/test_worldgen.c` were byte-identical between
the two trees at the time. The bound now names `FEATURE_OASIS` and the comment
says the line has to move with the enum, since there is no `FEATURE_COUNT`
sentinel to compare against.

```text
before the fix, on HEAD and on the working tree alike:
  check failed at tests/test_worldgen.c:232: a[i].type >= FEATURE_TOWER && a[i].type <= FEATURE_RUIN
after:
  living surface: grass 2327 flowers 273 cane 42 cactus 28 bush 58 mushrooms 260 snow 779 ice 73 birch 98 spruce 208
  all deterministic worldgen section checks passed
```

**ARM shipping build.** `build.ps1` — clean, `-Wall -Wextra`, zero warnings.

**Environment note.** Three things about this workspace, recorded because they
cost time and are not the project's fault:

- `zig` is not on the `PATH` (it is at `C:\tmp\minenano-ziglang\ziglang\zig.exe`
  here).
- A pre-existing `-Wunused-parameter` warning in `tests/test_world.c:18` aborts
  the suite when its stderr is merged into the PowerShell error stream. It was
  left alone: it is unrelated to this change set and only bites under a
  redirection the project's own entry point does not use.
- **The suite's own cleanup aborted the run, and that was fixed.** A host-level
  safe-delete guard refuses `Remove-Item -Recurse` on the suite's scratch
  directory under `build/tests/`. `-ErrorAction SilentlyContinue` suppresses a
  PowerShell error but not a *terminating* one raised by such a guard, so the
  suite died at the cave-lighting test and everything after it never ran.
  `tests/run.ps1` now wraps both cleanup calls in `try { } catch { }`, which is
  what the `-ErrorAction SilentlyContinue` was already trying to say: the suite
  must not fail because a scratch directory under `build/` could not be
  removed. This is a robustness fix to the harness, not an environment
  workaround — a terminating host error would defeat that intent anywhere.

**Files modified (19 project files, plus the assistant's own memory note):**

```text
build.ps1
scripts/build.sh
src/main.c
src/game/game.c
src/game/game.h
src/game/worldgen.h
src/renderer/voxel_renderer.c
src/renderer/voxel_renderer.h
tests/run.ps1
tests/render_preview.c
tests/render-preview.ps1
tests/test_worldgen.c          (pre-existing stale enum bound; see above)
docs/CHANGELOG.md
docs/CONTROLS.md
docs/FPS_OPPORTUNITIES.md
docs/LIMITATIONS.md
docs/NANO_MEMORY.md
docs/NANO_PERFORMANCE_PROFILE.md
docs/TESTING.md
```

`.workbuddy-ai/memory/MEMORY.md` and `.workbuddy-ai/memory/2026-09-29.md` are
also modified, but they are the assistant's working notes and not a change to
the project.

**Files added (6):**

```text
tests/test_furnace_labels.c          the furnace-label regression test
tests/shade_gate.c                   the face-lighting geometry/provenance gate
tests/substep_stream_ab.c            the §8 diagnostic and its permanent decision gate
docs/REVIEW_2026-09-29.md            the first review
docs/UX_GAMEPLAY_REVIEW_APPLIED.md   this document
docs/REVIEW_2_2026-09-29.md          the second review (opportunities, not applied)
```

---

## 11. Reproducing the evidence

The before/after captures come from two builds of the same harness: the working
tree, and a pristine `HEAD` extracted with `git archive HEAD | tar -x -C DIR`.
The harness (`tests/render_preview.c`) is copied into the `HEAD` tree so both
sides differ in nothing but the build.

```text
# preview harness, both sides
zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I include -I src/game -I src/renderer -I tests \
  tests/render_preview.c tests/preview_scenes.c src/game/shapes.c \
  src/game/game.c src/game/save.c src/game/world.c src/game/region_store.c \
  src/game/worldgen.c src/game/lod.c src/game/lod2.c src/renderer/sky.c \
  src/renderer/voxel_renderer.c -lm -o render_preview.exe

# a HUD scene (health, furnace-sand, pause, *-refused), 240x240, dist normal
./render_preview.exe out.ppm assets/minenano-atlas.ppm 0 -0.18 0.35 health \
    1 -1 -1 -1 -1 0 240 -1
# a world scene with the HUD off (faces, grass, overlook, water, sky, mining)
./render_preview.exe out.ppm assets/minenano-atlas.ppm 0 0 0 grass \
    2 -1 -1 -1 -1 0 240 -1 1 1 1 1 0

# the gate, both sides
zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -DMINENANO_TESTING \
  -I include -I src/game -I src/renderer -I tests tests/shade_gate.c \
  tests/preview_scenes.c src/game/shapes.c src/game/game.c src/game/save.c \
  src/game/world.c src/game/region_store.c src/game/worldgen.c src/game/lod.c \
  src/game/lod2.c src/renderer/sky.c src/renderer/voxel_renderer.c -lm \
  -o shade_gate.exe
./shade_gate.exe assets/minenano-atlas.ppm 240
```

---

**UX/GAMEPLAY REVIEW APLICADA — CALIBRATE E HUNGER NÃO FAZEM PARTE DO JOGO; FPS
SUBSTEP APENAS DIAGNOSTICADO.**
