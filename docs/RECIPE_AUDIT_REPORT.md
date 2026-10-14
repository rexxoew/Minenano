# Recipe catalog audit: 46 enums, 46 entries, 46 identities

**Verdict: PASS.** 46/46 enums map to their index; 46/46 table entries match
their expected identity; no orphans; no duplicates; ingredients and outputs
consistent; the crafting suite passes.

Two inconsistencies were found and are recorded below with their exact
location, their correction, and the regression that now guards them. One of
them was **not** in the recipe catalog — it was a test broken by the previous
phase's LOD2 change, and it is reported here because this audit is what found it.

The proof is executable: `tests/test_recipe_catalog.c`, registered in
`tests/run.ps1` and `tests/run.sh`. The matrix in §3 is printed by that test
(`--matrix`), not transcribed.

> **Update 2026-10-09.** The catalog has grown since this audit (46 → 105 rows:
> the farming set, the survival set, the completion batch, gold armor and
> TNT, the tool/food/material batch (gold tools, brick/snow blocks, paper,
> sugar, book, bowl, stew, cake, golden apple, dyes, wool, bookshelf,
> species planks) and pistons plus rideables. The
> report's method is unchanged and still runs: the test is dynamic — it derives
> the count from the table, and every new row was added to the snapshot, so the
> audit's guarantee ("no recipe changes without this file changing too") still
> holds. Only the counts printed in this document are historical.

Nothing in this phase touched the renderer, LOD1, LOD2, streaming or worldgen.
No UX was redesigned and no crafting functionality was added.

---

## 1. The relation, and how each link is checked

```text
CRAFT_RECIPE_X  ->  index  ->  MINENANO_CRAFT_RECIPES[index]  ->  identity
```

The hard part is that "identity" has to come from somewhere that is not the
table, or the check is a tautology. It is proved in two layers, and only one of
them is independent. The test says so in its own header, and so does this
report.

### Layer 1 — independent checks (the table is compared against something else)

| # | check | source of the expectation |
|---|---|---|
| 1a | the thirteen recipes in `docs/CRAFTING_RECIPES.md`, **cell by cell**: every grid cell, the ingredient it names, and the output count | the design document, written before this phase |
| 1b | tool recipes: the name encodes kind and tier, the output must decode to exactly that kind and tier, and the head ingredient must be the one that tier is made of, with the documented count for that kind (pickaxe/axe 3+2, shovel 1+2, sword 2+1) | the naming convention and the recipe shapes, not the table |
| 1c | a block recipe whose name carries ` xN` must produce N | the name |
| 1d | no duplicate names; no duplicate (output, ingredients) pair | the catalog itself, as a set |
| 1e | every output block must be placeable, or the recipe produces something unusable | `game_block_is_placeable` |
| 1f | an index past the end is refused by both `game_can_craft_recipe` and `game_craft_recipe` | the range contract |

### Layer 2 — the snapshot (all 46, field by field)

A hand-written row per recipe, compared on name, output kind, output id, output
count, ingredient count, each of the three ingredients (kind, id, count) and the
nine pattern cells.

**This layer is not independent** — it was written by reading the table — and it
does not claim to be. Its job is the one the phase actually asked for: **no
recipe may change without this file changing too.** A row that fails Layer 2 but
passes Layer 1 is a change that needs a decision, not a bug.

Result: `46 recipes, 13 documented, 3441 checks, 0 failures`.

### The detector is not vacuous — three negative controls

Run against scratch copies of `game.c` in `build/audit-scratch/`, so the tree
was never touched:

| perturbation | caught by | message |
|---|---|---|
| `IRON BLOCK` output changed to `BLOCK_GOLD_BLOCK` | the `_Static_assert` in `game.c`, **at compile time** | `CRAFT_RECIPE_IRON_BLOCK is not the iron-block row` |
| `LADDER x3` output changed to `BLOCK_FENCE` | Layer 2 only | `row 6 (LADDER x3): output_id is 85, snapshot says 65` |
| `IRON AXE` head changed from iron to diamond | Layer 2 **and** Layer 1b | `row 15: "IRON AXE" head is {1,1,3}, expected {1,4,3}` |

The third is the important one: it is caught by the *independent* rule, which is
what "ingredientes pertençam à receita errada" needs.

---

## 2. Findings

### Finding 1 — the torch's pattern was one row above the documented shape (corrected)

**Where:** `MINENANO_CRAFT_RECIPES[CRAFT_RECIPE_TORCH]`, `src/game/game.c`.
**What:** the pattern was `{0,1,0, 0,2,0, 0,0,0}` — coal in row 0, stick in
row 1. `docs/CRAFTING_RECIPES.md` specifies `... /.K. /.S.` — rows 1 and 2.
**Why it is the table that was wrong:** of the thirteen documented recipes,
**twelve matched exactly** and only this one was displaced by one row, which is
the signature of a transcription slip rather than a change of convention.
**Impact:** cosmetic only. `pattern` is read by `draw_inventory_craft` and by
nothing else — the craft reads `ingredients[]` — so no item, quantity,
ingredient or save was affected.
**Correction:** the pattern is now `{0,0,0, 0,1,0, 0,2,0}`.
**Regression:** Layer 1a checks all nine cells of all thirteen documented
recipes against the document, so this cannot come back.

**Before:**

```text
FAIL tests/test_recipe_catalog.c:407: doc "TORCH" cell 1 is empty, the table draws ingredient 1 there
FAIL tests/test_recipe_catalog.c:430: doc "TORCH" cell 4 wants 'K' (slot 0), the table draws 2 there
FAIL tests/test_recipe_catalog.c:430: doc "TORCH" cell 7 wants 'S' (slot 1), the table draws 0 there
recipe catalog integrity FAILED
recipe catalog: 46 recipes, 13 documented, 3441 checks, 3 failures
```

**After:**

```text
recipe catalog: 46 recipes, 13 documented, 3441 checks, 0 failures
all recipe catalog integrity checks passed successfully!
```

### Finding 2 — a dead macro that named an ingredient kind that does not exist (removed)

**Where:** `src/game/game.c`, next to `RB` and `RM`:

```c
#define RPICK(id, count) {RECIPE_PICKAXE, (id), (count)}
```

`RECIPE_PICKAXE` has never existed — the kinds are `RECIPE_BLOCK`,
`RECIPE_MATERIAL` and `RECIPE_TOOL` — and the macro was never expanded, so it
compiled and sat there looking like a supported ingredient kind.
**Impact:** none at runtime. It is a trap for the next person adding a recipe.
**Correction:** removed, with a comment recording why.

### Finding 3 — a test broken by the previous phase, and the suite could not see it

**Where:** `tests/test_lod2_save.c:97`, `CHECK(a.lod2 != NULL)`.
**What:** the previous phase made `game_alloc` stop creating the LOD2 cache
unconditionally, because the renderer leaves LOD2 off by default and streaming it
cost 65,536 worldgen derivations per chunk for a cache no ray reads. The test
still asserted the cache always exists.

```text
check failed at tests/test_lod2_save.c:97: a.lod2 != NULL
```

**Why the suite did not catch it:** `test_lod2_save` is the eleventh test in
`tests/run.ps1`, and the script stops at the eighth on a sandbox hook. **The
suite had never reached it.** This is the failure mode the phase brief warned
about, and it is why §5 reports each test individually.
**Correction:** the test now asserts the new contract — `lod2 == NULL` after
`game_alloc`, then `game_set_lod2_enabled(&game, 1)` to ask for the cache, which
is what `main.c` does when the renderer wants it. The intent of the test (save,
close, reload, byte-identical distant representation) is unchanged.
**Regression:** the `lod2 == NULL` assertion is itself the guard for the LOD2
policy, in both halves of the test.

```text
lod2 save/load: 6b9a511f -> 6b9a511f
all LOD2 save/load checks passed
```

### Observation — four slab recipes produce the same block

**Where:** rows 33–36. `WOOD SLAB`, `COBBLE SLAB`, `STONE SLAB` and
`SANDSTONE SLAB` all output `BLOCK_SLAB`, and the block registry has exactly one
slab id (`BLOCK_SLAB = 44`, plus `BLOCK_DOUBLE_SLAB = 43`).

This is **not** one of the failure modes the phase listed — the four are not
duplicate recipes (their ingredients differ) and no output is swapped (there is
no other slab to swap with) — so the audit reports it rather than failing it,
and it passes as written.

It is still a real coherence problem: making a "COBBLE SLAB" gives a generic
`SLAB`, and the player pays cobblestone for it. It is left as-is because every
available correction is out of scope for this phase:

- adding four slab block ids is new functionality **and** a renderer/atlas
  change, both forbidden here;
- renaming the recipes to what they produce is a UX change, also forbidden.

**Decision needed from you**, not from this audit. The current behaviour is
pinned by Layer 2, so whatever is decided will not happen by accident.

---

## 3. The audit matrix

Printed by `./build/tests/test_recipe_catalog.exe --matrix`, which reads the same
data the checks read.

| # | enum | idx | expected identity | real identity | ingredients | output | result |
|---|---|---:|---|---|---|---|---|
| 0 | CRAFT_RECIPE_FURNACE | 0 | FURNACE | FURNACE | COBBLESTONE x8 | FURNACE x1 | PASS |
| 1 | CRAFT_RECIPE_CHEST | 1 | CHEST | CHEST | PLANKS x8 | CHEST x1 | PASS |
| 2 | CRAFT_RECIPE_TORCH | 2 | TORCH x4 | TORCH x4 | COAL x1 + STICK x1 | TORCH x4 | PASS |
| 3 | CRAFT_RECIPE_WOOD_STAIRS | 3 | WOOD STAIRS x4 | WOOD STAIRS x4 | PLANKS x6 | WOOD STAIRS x4 | PASS |
| 4 | CRAFT_RECIPE_COBBLE_STAIRS | 4 | COBBLE STAIRS x4 | COBBLE STAIRS x4 | COBBLESTONE x6 | COBBLESTONE STAIRS x4 | PASS |
| 5 | CRAFT_RECIPE_FENCE | 5 | FENCE x2 | FENCE x2 | STICK x6 | FENCE x2 | PASS |
| 6 | CRAFT_RECIPE_LADDER | 6 | LADDER x3 | LADDER x3 | STICK x7 | LADDER x3 | PASS |
| 7 | CRAFT_RECIPE_TRAPDOOR | 7 | TRAPDOOR x2 | TRAPDOOR x2 | PLANKS x6 | TRAPDOOR x2 | PASS |
| 8 | CRAFT_RECIPE_WOOD_DOOR | 8 | WOOD DOOR x3 | WOOD DOOR x3 | PLANKS x6 | WOOD DOOR x3 | PASS |
| 9 | CRAFT_RECIPE_WOOD_PICK | 9 | WOOD PICKAXE | WOOD PICKAXE | PLANKS x3 + STICK x2 | TOOL kind 1 tier 1 | PASS |
| 10 | CRAFT_RECIPE_STONE_PICK | 10 | STONE PICKAXE | STONE PICKAXE | COBBLESTONE x3 + STICK x2 | TOOL kind 1 tier 2 | PASS |
| 11 | CRAFT_RECIPE_IRON_PICK | 11 | IRON PICKAXE | IRON PICKAXE | IRON INGOT x3 + STICK x2 | TOOL kind 1 tier 3 | PASS |
| 12 | CRAFT_RECIPE_DIAMOND_PICK | 12 | DIAMOND PICKAXE | DIAMOND PICKAXE | DIAMOND x3 + STICK x2 | TOOL kind 1 tier 4 | PASS |
| 13 | CRAFT_RECIPE_WOOD_AXE | 13 | WOOD AXE | WOOD AXE | PLANKS x3 + STICK x2 | TOOL kind 2 tier 1 | PASS |
| 14 | CRAFT_RECIPE_STONE_AXE | 14 | STONE AXE | STONE AXE | COBBLESTONE x3 + STICK x2 | TOOL kind 2 tier 2 | PASS |
| 15 | CRAFT_RECIPE_IRON_AXE | 15 | IRON AXE | IRON AXE | IRON INGOT x3 + STICK x2 | TOOL kind 2 tier 3 | PASS |
| 16 | CRAFT_RECIPE_DIAMOND_AXE | 16 | DIAMOND AXE | DIAMOND AXE | DIAMOND x3 + STICK x2 | TOOL kind 2 tier 4 | PASS |
| 17 | CRAFT_RECIPE_WOOD_SHOVEL | 17 | WOOD SHOVEL | WOOD SHOVEL | PLANKS x1 + STICK x2 | TOOL kind 3 tier 1 | PASS |
| 18 | CRAFT_RECIPE_STONE_SHOVEL | 18 | STONE SHOVEL | STONE SHOVEL | COBBLESTONE x1 + STICK x2 | TOOL kind 3 tier 2 | PASS |
| 19 | CRAFT_RECIPE_IRON_SHOVEL | 19 | IRON SHOVEL | IRON SHOVEL | IRON INGOT x1 + STICK x2 | TOOL kind 3 tier 3 | PASS |
| 20 | CRAFT_RECIPE_DIAMOND_SHOVEL | 20 | DIAMOND SHOVEL | DIAMOND SHOVEL | DIAMOND x1 + STICK x2 | TOOL kind 3 tier 4 | PASS |
| 21 | CRAFT_RECIPE_WOOD_SWORD | 21 | WOOD SWORD | WOOD SWORD | PLANKS x2 + STICK x1 | TOOL kind 4 tier 1 | PASS |
| 22 | CRAFT_RECIPE_STONE_SWORD | 22 | STONE SWORD | STONE SWORD | COBBLESTONE x2 + STICK x1 | TOOL kind 4 tier 2 | PASS |
| 23 | CRAFT_RECIPE_IRON_SWORD | 23 | IRON SWORD | IRON SWORD | IRON INGOT x2 + STICK x1 | TOOL kind 4 tier 3 | PASS |
| 24 | CRAFT_RECIPE_DIAMOND_SWORD | 24 | DIAMOND SWORD | DIAMOND SWORD | DIAMOND x2 + STICK x1 | TOOL kind 4 tier 4 | PASS |
| 25 | CRAFT_RECIPE_SHEARS | 25 | SHEARS | SHEARS | IRON INGOT x2 | TOOL kind 5 tier 5 | PASS |
| 26 | CRAFT_RECIPE_IRON_BLOCK | 26 | IRON BLOCK | IRON BLOCK | IRON INGOT x9 | IRON BLOCK x1 | PASS |
| 27 | CRAFT_RECIPE_GOLD_BLOCK | 27 | GOLD BLOCK | GOLD BLOCK | GOLD INGOT x9 | GOLD BLOCK x1 | PASS |
| 28 | CRAFT_RECIPE_DIAMOND_BLOCK | 28 | DIAMOND BLOCK | DIAMOND BLOCK | DIAMOND x9 | DIAMOND BLOCK x1 | PASS |
| 29 | CRAFT_RECIPE_LAPIS_BLOCK | 29 | LAPIS BLOCK | LAPIS BLOCK | LAPIS x9 | LAPIS BLOCK x1 | PASS |
| 30 | CRAFT_RECIPE_JUKEBOX | 30 | JUKEBOX | JUKEBOX | PLANKS x8 + DIAMOND x1 | JUKEBOX x1 | PASS |
| 31 | CRAFT_RECIPE_NOTE_BLOCK | 31 | NOTE BLOCK | NOTE BLOCK | PLANKS x8 + REDSTONE x1 | NOTE BLOCK x1 | PASS |
| 32 | CRAFT_RECIPE_SANDSTONE | 32 | SANDSTONE | SANDSTONE | SAND x4 | SANDSTONE x1 | PASS |
| 33 | CRAFT_RECIPE_WOOD_SLAB | 33 | WOOD SLAB x6 | WOOD SLAB x6 | PLANKS x3 | SLAB x6 | PASS |
| 34 | CRAFT_RECIPE_COBBLE_SLAB | 34 | COBBLE SLAB x6 | COBBLE SLAB x6 | COBBLESTONE x3 | SLAB x6 | PASS |
| 35 | CRAFT_RECIPE_STONE_SLAB | 35 | STONE SLAB x6 | STONE SLAB x6 | STONE x3 | SLAB x6 | PASS |
| 36 | CRAFT_RECIPE_SANDSTONE_SLAB | 36 | SANDSTONE SLAB x6 | SANDSTONE SLAB x6 | SANDSTONE x3 | SLAB x6 | PASS |
| 37 | CRAFT_RECIPE_IRON_DOOR | 37 | IRON DOOR x3 | IRON DOOR x3 | IRON INGOT x6 | IRON DOOR x3 | PASS |
| 38 | CRAFT_RECIPE_SIGN | 38 | SIGN x3 | SIGN x3 | PLANKS x6 + STICK x1 | STANDING SIGN x3 | PASS |
| 39 | CRAFT_RECIPE_LEVER | 39 | LEVER | LEVER | STICK x1 + COBBLESTONE x1 | LEVER x1 | PASS |
| 40 | CRAFT_RECIPE_STONE_BUTTON | 40 | STONE BUTTON | STONE BUTTON | STONE x1 | STONE BUTTON x1 | PASS |
| 41 | CRAFT_RECIPE_WOOD_PLATE | 41 | WOOD PLATE | WOOD PLATE | PLANKS x2 | WOOD PRESSURE PLATE x1 | PASS |
| 42 | CRAFT_RECIPE_STONE_PLATE | 42 | STONE PLATE | STONE PLATE | STONE x2 | STONE PRESSURE PLATE x1 | PASS |
| 43 | CRAFT_RECIPE_REDSTONE_TORCH | 43 | REDSTONE TORCH | REDSTONE TORCH | STICK x1 + REDSTONE x1 | REDSTONE TORCH ON x1 | PASS |
| 44 | CRAFT_RECIPE_RAIL | 44 | RAIL x16 | RAIL x16 | IRON INGOT x6 + STICK x1 | RAIL x16 | PASS |
| 45 | CRAFT_RECIPE_POWERED_RAIL | 45 | POWERED RAIL x6 | POWERED RAIL x6 | GOLD INGOT x6 + STICK x1 + REDSTONE x1 | POWERED RAIL x6 | PASS |

Note the "expected identity" column is the *recipe's* name, which is a display
label, and the "output" column is the *registered block* name. They differ in
several rows — `COBBLE STAIRS` vs `COBBLESTONE STAIRS`, `SIGN` vs
`STANDING SIGN`, `WOOD PLATE` vs `WOOD PRESSURE PLATE`, `REDSTONE TORCH` vs
`REDSTONE TORCH ON`, `SLAB` for all four slabs. Those are abbreviations in the
label, not mismatched outputs; the audit checks the label against the output id,
not against the registered string, for exactly that reason.

## 4. Bidirectional coverage

| direction | how | result |
|---|---|---|
| enum -> table | `SNAPSHOT[i].enum_value == i` for all 46, plus `CRAFT_RECIPE_COUNT == MINENANO_CRAFT_RECIPE_COUNT` | 46/46 |
| table -> enum | every table row `i` has a snapshot row whose `enum_value` is `i`; the two counts are equal, so there is no row without an enum | 46/46 |
| orphans | count equality in both directions, and the index check above | none |
| duplicates | pairwise name comparison, and pairwise (output kind, id, count, ingredient multiset) comparison | none |
| index range | `game_can_craft_recipe` and `game_craft_recipe` with `count + 0..7`, and with `NULL` | all refused |

## 5. Regression — what was actually executed

`tests/run.ps1` **cannot be run to completion in this environment.** It stops
after the eighth test on a sandbox hook that refuses to delete
`build/tests/minenano-cave-test`:

```text
CAUGHT: [safe-delete][SAFE_DELETE_FAIL_CLOSED] ... "reason":"trash-failed"
```

Everything it reaches passes. Because of that — and because Finding 3 is exactly
a test the suite never reached — every test after the block was built and run
individually:

| # | test | result |
|---:|---|---|
| 1 | `test_shapes` | PASS (suite) |
| 2 | `test_game` | PASS (suite) |
| 3 | `test_craft_recipe` | PASS (suite) |
| 4 | `test_recipe_catalog` | PASS (suite) |
| 5 | `test_target_plants` | PASS (suite) |
| 6 | `test_world` | PASS (suite) |
| 7 | `test_light` | PASS (suite) |
| 8 | `test_cave_light` | PASS (suite, then the sandbox block on cleanup) |
| 9 | `test_region_store` | PASS (individual) |
| 10 | `test_persistence` | PASS (individual) |
| 11 | `test_lod2_save` | **FAIL before Finding 3's correction, PASS after** |
| 12 | `test_worldgen` | PASS |
| 13 | `test_lod` | PASS |
| 14 | `test_streaming_order` | PASS |
| 15 | `test_lod_temporal` | PASS |
| 16 | `test_calib` | PASS |
| 17 | `test_sky` | PASS |
| 18 | `test_renderer` | PASS |
| 19 | `lod_post_fog_cap` | PASS |
| 22 | `test_input_map` | PASS |
| 23 | `test_input_events` | PASS |
| 24 | `test_input_tap_hold` | PASS |
| 25 | `test_lod_input` | PASS |
| 26 | `playtest_session` | **not run in full**; its `build` scenario was run earlier this session and reported `slowest frame: 125.0 ms` |
| 28 | `test_controls_integration` | PASS |

**The full suite is not claimed green.** 25 of 26 test binaries were executed and
pass; `playtest_session` was run only in part, and the scripted suite does not
reach past test 8 in this environment.

## 6. Files changed

| file | change |
|---|---|
| `src/game/game.c` | torch pattern corrected to the documented shape; dead `RPICK` macro removed |
| `tests/test_recipe_catalog.c` | **new** — the integral audit, the snapshot, the independent checks, and `--matrix` |
| `tests/test_lod2_save.c` | asserts the new LOD2 policy and asks for the cache explicitly |
| `tests/run.ps1`, `tests/run.sh` | register `test_recipe_catalog` |
| `docs/CRAFTING_RECIPES.md` | the stale interface description corrected; the 46-recipe catalog and this report cross-referenced |
| `docs/RECIPE_AUDIT_REPORT.md` | **new** — this report |

No recipe's ingredients, output, output count or category was changed. The only
edit to a recipe is the torch's `pattern`, which is the picture and is read by
nothing but the pane that draws it.

## 7. Reproducing

```text
zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -I src/game \
    tests/test_recipe_catalog.c src/game/shapes.c src/game/game.c \
    src/game/save.c src/game/world.c src/game/region_store.c \
    src/game/worldgen.c src/game/lod.c src/game/lod2.c -lm \
    -o build/tests/test_recipe_catalog.exe
HOME="$PWD/build/tests" ./build/tests/test_recipe_catalog.exe
HOME="$PWD/build/tests" ./build/tests/test_recipe_catalog.exe --matrix
```
