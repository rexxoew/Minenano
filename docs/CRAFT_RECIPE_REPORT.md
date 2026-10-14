# Crafting by recipe: audit, gaps, and proof

**Status:** complete. The player selects a recipe and confirms; the game checks
the ingredients, consumes them and produces the result. There is no grid to
assemble and never was a code path that required one — see §1, which is the
finding that made most of the requested work a *verification* rather than an
implementation.

Nothing in this phase touched the raycaster, LOD1, LOD2, the section skip, the
section-entry test, water, or any performance code.

> **Update 2026-10-09.** The catalog has grown since this report (46 → 105 rows).
> The model it audits — recipe-first, `pattern` as picture only, enum as the
> table's index list, the `_Static_assert` guard — is unchanged; only the counts
> printed below are historical. One structural note since: cake made the
> ingredient array four wide (`ingredients[4]`, older rows use three or fewer).
> See `docs/RECIPE_AUDIT_REPORT.md` for the current
> numbers and `docs/CRAFTING_RECIPES.md` for the added batches.

---

## 1. Audit: the model already is the requested model

`CraftRecipe` (`src/game/game.h`) carries everything the brief asks for:

```c
typedef struct {
    const char *name;
    uint8_t output_kind;      /* RECIPE_BLOCK | RECIPE_TOOL */
    uint8_t output_id;
    uint8_t output_count;
    uint8_t ingredient_count;
    RecipeIngredient ingredients[3];
    uint8_t pattern[9];       /* 1-based indices into ingredients; 0 is empty */
} CraftRecipe;
```

**`pattern` is a picture.** `game_can_craft_recipe` and `game_craft_recipe`
iterate `ingredients[]` and never read `pattern[]`. There is no grid state in
`Game`, nothing that writes one, and therefore no way for a recipe to require
one. The visual grid the pane draws is produced from `pattern` and consumed by
nothing else. That is the "no manual assembly" requirement, satisfied by
construction rather than by convention.

`game_can_craft_recipe` (`game.c`) validates, in order: the output kind; for a
tool, that the tier is not a downgrade of what is equipped; for a block, that it
is placeable and that `inventory + output_count <= 99`; then every ingredient's
availability. `game_craft_recipe` re-runs the check, subtracts each ingredient,
adds the output (or equips the tool), and calls `mark_persistent_change`.

**The catalog is 46 recipes**, well beyond the 19 the `CRAFT_RECIPE_*` enum used
to name.

### A real defect the audit found

The `CRAFT_RECIPE_*` names are indices into `MINENANO_CRAFT_RECIPES`, and the
list had drifted out of step with the table **at index 13**. From there on every
name was wrong: `CRAFT_RECIPE_DIAMOND_BLOCK` (15) named a row the table fills
with **IRON AXE**, `CRAFT_RECIPE_JUKEBOX` (17) named WOOD SHOVEL, and so on. It
survived because the only two uses in the tree — `CRAFT_RECIPE_WOOD_STAIRS` and
`CRAFT_RECIPE_WOOD_PICK` — both sit below the break.

Fixed: the enum now names all 46 rows in table order, and `game.c` carries
`_Static_assert`s that check the count and five specific rows. The next
insertion that forgets the list fails the build instead of the player. No
behaviour changes: the two names in use keep their values.

## 2. Gaps that were real, and what was done

| gap | what was done |
|---|---|
| The craft pane's control hint never named the recipe keys. It read `A MAKE  SELECT TAB  B CLOSE`, so a player who reached the pane had no way to learn the recipe could be changed — and this is the one screen where up/down and left/right do different things. | The hint is now `UP DN RECIPE  LEFT RIGHT PAGE  A MAKE  B CLOSE`. |
| Readiness was a bare word in the corner. | It is a bordered chip, `READY` in green or `MISSING` in red, at the top right of the pane. |
| No capture of the craft pane's failure state existed. | `tests/render_preview.c` gained a `craftmissing` overlay, so the MISSING chip and the red cost lines can be looked at rather than assumed. |

Everything else the brief lists was already displayed: recipe name, the recipe
index (`16/46`), the output and its count, and a per-ingredient `NAME have/need`
line coloured by whether it is satisfied. The grid is drawn, not editable.

## 3. The flow, and where each step is enforced

| step | code |
|---|---|
| INVENTORY | `INPUT_INVENTORY` sets `inventory_open`; `draw_inventory` renders the pane `game->inventory_tab` names |
| ABA CRAFT | `INPUT_CRAFT` cycles `inventory_tab`; the CRAFT pane is `draw_inventory_craft` |
| SELECIONAR RECEITA | up/down = ±1 recipe, left/right = ±5 (a page), both circular; `game->crafting_selection` |
| CONFIRMAR | `INPUT_MENU_CONFIRM` -> `game_craft_recipe(game, game->crafting_selection)` |
| INGREDIENTES CONSUMIDOS | `game_craft_recipe` removes `ingredients[i].count` from the slot pool (`game_inv_remove`) |
| ITEM PRODUZIDO | `game_inv_add` stores `output_count` across stacks, or the tool slot is equipped |
| feedback | `STATUS_CRAFTED` or `STATUS_NEED_MATERIALS`, drawn as the HUD toast |

Standing at a crafting table opens the same screen on the same pane
(`draw_crafting` is a three-line wrapper over `draw_inventory_screen`), so there
is one recipe browser in the program and not two that can drift apart.

## 4. Tests

`tests/test_craft_recipe.c`, registered in `tests/run.ps1` and `tests/run.sh`.
It drives only the recipe index and the slot pool totals — which is itself
the assertion that no grid state exists.

| the brief asked for | the test |
|---|---|
| receita válida | consumes exactly, produces exactly, `state_revision` advances |
| ingrediente faltando | `can` false, `craft` false, **no partial consumption**, and one more ingredient flips it |
| múltiplas unidades | TORCH x4, RAIL x16, LADDER x3, WOOD DOOR x3 produce `output_count` |
| craft repetido | 5 crafts in a row, then refusal when the stock runs out |
| inventário cheio | at 99 the craft is refused and **nothing is consumed**; one below the limit succeeds |
| seleção da receita | up/down move ±1 and wrap; left/right move ±5 and wrap |
| navegação circular | backwards past 0 lands on the last recipe, forwards past the end lands on 0, right from the last lands on 4 |
| save/load | craft a DIAMOND BLOCK, save, load into a game started with another seed, both the result and the consumption are intact |
| persistência após craft | the same, plus `state_revision` changing so the autosave notices |

Plus two sweeps over the whole catalog: every recipe is well formed (name,
ingredient ids in range for their kind, `pattern` cells within
`ingredient_count`), and every recipe is **reachable** — stocked and crafted in
turn, with the output landing exactly.

Result:

```text
catalog: 46 recipes well formed and craftable
all craft-by-recipe checks passed successfully!
```

## 5. Regression

Run and observed, not assumed:

| test | result |
|---|---|
| `test_game` | `all game logic, world and collision checks passed successfully!` |
| `test_craft_recipe` | `all craft-by-recipe checks passed successfully!` |
| `test_controls_integration` | `RG Nano menu and inventory input integration checks passed` |
| `test_persistence` (save/load) | `... 2 saves, region r.0.0 + r.1.1 verified on disk, 0 divergences` |
| `test_renderer` | `240x240 voxel renderer smoke checks passed` |
| `test_shapes`, `test_target_plants`, `test_world`, `test_light`, `test_cave_light`, `test_input_map`, `test_input_tap_hold` | pass |
| ARMv7 release build | clean under `-Wall -Wextra` |

**`tests/run.ps1` cannot be run to completion in this environment.** It stops on
a sandbox hook that refuses to delete `build/tests/minenano-cave-test` —
`[safe-delete][SAFE_DELETE_FAIL_CLOSED]` — which is a harness-environment
restriction, not a failing check. Everything the script reaches before that
point passes, including the new craft test, and the tests after it were built and
run individually. **The full suite is not claimed green.**

## 6. Answers to the questions the phase was asked

- **O jogador consegue selecionar receita?** Yes. Up/down walks the catalog,
  left/right jumps a page, both wrap. Tested through `game_update`, not by
  calling the fields.
- **Consegue craftar sem montar manualmente?** Yes, and it could not do
  otherwise: no grid state exists in `Game`, and the craft functions read
  `ingredients[]` and never `pattern[]`.
- **Ingredientes são consumidos corretamente?** Yes — exactly
  `ingredients[i].count` each, and a refused craft consumes nothing (asserted
  for both the missing-ingredient and the full-inventory refusals).
- **O resultado é persistente?** Yes. Inventory, materials and the tool slot are
  all in the MNR2 manifest; the test crafts, saves, reloads into a
  differently-seeded game, and finds both the product and the consumption.
- **Controles funcionam?** Yes, driven end to end through `game_update` with the
  real input bitmasks.
- **Testes passam?** The new test and every test that touches this change pass.
  The full `run.ps1` suite is **not** claimed green — see §5.

## 7. Left alone, deliberately

`game_craft` — the old helper that crafted a code-chosen recipe — still exists
and is now called only from `tests/test_game.c`. It is the function whose
`INPUT_CRAFT` fallback was removed in the previous phase. It is not dead code
(a test uses it), but it is no longer reachable from the game. Worth deleting
when the test that uses it is updated.
