# Inventory, hotbar and crafting: one screen, three panes

**Status:** reworked. The screen the phase asked for is in place: the player's
real inventory, a read-only catalog and a result-first recipe browser are one
panel with three panes, operated by six verbs, with the hotbar referencing the
pool instead of copying it.

The question this phase was judged on:

> Um jogador consegue administrar seu inventário inteiro sem lutar contra a
> interface?

Answer and evidence in §9.

---

## 1. The model

```text
INVENTORY  = state: the 36-slot InvSlot pool (kind, id, count)
CATALOG    = library: every block + every material, read-only
HOTBAR     = 9 references into the pool (slot indices), never a copy
selected_block = derived cache of what placement uses
inv_cursor  = which slot the pane points at (screen state)
inv_source  = which slot is marked for a move (an INDEX, screen state)
```

Three rules the implementation keeps:

1. **Nothing is held outside the pool.** A "pick up" is a mark — a slot index
   — not a detached stack, so a save, a crash or closing the screen mid-move
   cannot lose an item. `inv_source` is reset to `INV_SOURCE_NONE` on open, on
   close, on pause and on load.
2. **The hotbar references slots.** Binding a shortcut stores the slot index
   (`game_hotbar_bind`), so every later pickup, consume, craft or drop that
   changes that stack shows up in the bar in the same frame. There is no
   second inventory for the bar to drift out of step with.
3. **The catalog cannot mutate.** The pane that used to double as "what I own"
   and "what exists" is split precisely so a browsing press cannot be mistaken
   for a pickup: `A`, `L+A`, `L+X` and `R` on CATALOG answer `READ ONLY`.

### New slot operations (pure, unit-tested)

```c
unsigned inv_stack_limit(uint8_t kind);          /* 99 blocks / 64 materials */
unsigned inv_transfer(InvSlot*, from, to, amount, max_stack);
void     inv_swap_slots(InvSlot*, a, b);
```

`inv_transfer` moves into an empty slot, merges up to the cap, and refuses a
different kind (the caller swaps). It returns what actually moved, so the
verbs can never report a move that did not happen.

---

## 2. The three panes

| pane | content | opens with |
|---|---|---|
| **INVENTORY** | the 36 slots (9×4), empty and occupied, with the pool's own counts; detail line (name, `X<qty>`, `<qty>/<cap>`, equipped tool); the 9 hotbar references below | `L+Y` / `E` (default pane) |
| **CATALOG** | 101 blocks in placement order + 13 materials, paged 8×6, `HAVE <n>` and `BLOCK`/`ITEM` for the entry under the cursor — consultation only | `SELECT` from INVENTORY |
| **CRAFT** | the recipe browser: category tabs, item, variants, `[ICON] name qty`, `REQUIRED` with `have/need` per ingredient and a drawn ✓/✕, and `[CRAFT]` lit only when it can be made | `SELECT` twice, or `Select` anywhere in the world / at a table |

Both entry points (`draw_inventory` and `draw_crafting`) still draw through
`draw_inventory_screen`, so the table screen and the inventory pane cannot
drift apart.

---

## 3. Controls — the six verbs

Documented for the device in [CONTROLS.md](CONTROLS.md) §6.2.

| verb | button (INVENTORY pane) | behavior |
|---|---|---|
| **MOVE / MOVE STACK** | `A` | 1st press marks the stack (`SELECTED`); 2nd press on the same slot unmarks; 2nd press elsewhere **moves** — empty target takes the whole stack, matching stack merges up to the cap, different stack swaps (`MOVED`) |
| **SPLIT** | `L+X` | half of the marked stack into the pointed slot (`SPLIT`); no mark → `SELECT A SLOT` |
| **DROP** | `L+A` | one item from the pointed slot; when the mark is on that slot, the whole stack goes. Becomes a collectable entity (`DROPPED`). If the entity pool is full the stack is put back — a drop never destroys |
| **QUICK TRANSFER / EQUIP** | `R` | points the focused hotbar shortcut at the pointed slot (`EQUIPPED`); an empty slot clears the shortcut (`HOTBAR CLEARED`); a material refuses (`CANNOT MOVE`) because the bar renders blocks |
| **USE** | `Y` | eats the food in the pointed slot (`ATE` / `NOTHING TO EAT`) |
| **select / navigate** | D-pad | 9×4 cursor; `L+←/→` walks the nine shortcuts |

Every refusal raises a toast on the panel's own reserved line, so no press
ever looks dead on a 240x240 screen.

---

## 4. Crafting

The model is unchanged — `CATEGORY → ITEM → REQUIREMENTS → CRAFT`, all
recipes visible from the start, no grid, no discovery, no tutorial — and the
presentation now answers *why*:

```text
[ ICON ]  IRON PICKAXE   X1
REQUIRED
------------------------
IRON       02/03        ✕
STICK      02/02        ✓
         [ CRAFT ]          <- lit only when READY
```

- One line per ingredient: name, `have/need`, and a **drawn** tick or cross
  (the bitmap font has neither glyph; a missing glyph would draw a hole).
- The output always shows `[ICON] name and quantity` — blocks, materials and
  tools alike. Tools draw the atlas sprite or the provisional glyph, never
  text alone (the §4 icon contract from the audit).
- **Overflow:** what does not fit in the pool drops at the player's feet
  instead of being destroyed. `game_can_craft_recipe` allows the craft when
  there is room *or* a free entity cell, and refuses (spending nothing) only
  when neither exists.

---

## 5. What was removed

- The old `BLOCKS` pane as an inventory (it was a catalog with pin/drop
  actions), and the `ITEMS` pane as a counter list (food now lives on the slot
  you point at, `Y`).
- `inventory_move_selection`, which skipped unstocked entries: the catalog
  cursor is linear over the whole library now, and `selected_block` follows
  only an entry the player can actually place.
- The duplicated material-name table in the renderer (`inventory_materials`):
  the catalog reads `game_block_name` / `game_item_name`, one list.

---

## 6. Screens

Captured at 240x240 (`tests/render-preview.ps1`, its default `-Size 240`). The
PNGs land in `build/`, and the list below is the phase's own record of the
layout as it stands after the visual pass (each capture read back at 3-5x
nearest-neighbour zoom, not just assumed from the code; `craft-multi3` also
checked row by row in pixels, see §7).

```text
tests/render-preview.ps1 -Overlay inventory         -OutputName inventory
tests/render-preview.ps1 -Overlay catalog           -OutputName catalog
tests/render-preview.ps1 -Overlay craft             -OutputName craft
tests/render-preview.ps1 -Overlay craftmissing      -OutputName craftmissing
tests/render-preview.ps1 -Overlay craft-multi       -OutputName craft-multi
tests/render-preview.ps1 -Overlay craft-multi3      -OutputName craft-multi3
tests/render-preview.ps1 -Overlay crafting          -OutputName crafting
tests/render-preview.ps1 -Overlay inventory-refused -OutputName inventory-refused
tests/render-preview.ps1 -Overlay craft-refused     -OutputName craft-refused
tests/render-preview.ps1 -Overlay furnace           -OutputName furnace
tests/render-preview.ps1 -Overlay health            -OutputName health
```

| capture | shows |
|---|---|
| `inventory` | 9x4 pool grid, cursor cell, mark underline, name + `X<n>` + `<n>/<cap>` + tool line, `MARKED` badge, hotbar strip, verb hint |
| `catalog` | one 8x6 page of 48 entries with `HAVE <n>`, the `1/3` counter, the `BLOCK`/`ITEM` tag, read-only hint |
| `craft` | the pane reached from the inventory tab, on a recipe the player can make (`READY`, lit `[CRAFT]`) |
| `craftmissing` | the same pane with the ingredient absent: red line, `X` mark, dim `[CRAFT]` |
| `craft-multi` | the mixed `REQUIRED` case at the depth most recipes reach: one line green with `✓`, the next red with `✕` |
| `craft-multi3` | the **tallest** `REQUIRED` block the table can hold — three lines (`POWERED RAIL`), two green and the third red |
| `crafting` | the contextual crafting-table screen — **byte-identical** to `craft` (`298876cbe5a2f24f06c1448556cf7bb5`), which is the point of the shared frame |
| `inventory-refused` | an action refused from inside the panel: the toast takes the reserved hint line |
| `craft-refused` | the same for the craft pane (`NEED MATERIALS`) |
| `furnace` | the only container screen the game has |
| `health` | the hearts row above the hotbar |

**CONTAINER** maps to the furnace screen: it is the
only container the game implements (there is no chest inventory yet), so it is
the screen that has to hold the `CONTAINER + PLAYER INVENTORY` philosophy when
one exists.

**What the pass found.** All eleven render clean: no clipping, no overlap, no text
under the panel's reserved line. Two things were wrong, and both are fixed:

- `craft`, `craftmissing` and `craft-refused` set `crafting_selection` by hand,
  so the category/group/variant header kept the default row (`PICK`, `1/5`,
  `WOOD / STONE / IRON / DIAMOND`) over a recipe from another category. The
  overlays now move the cursor onto the recipe the way UP/DOWN does, so the
  header and the recipe always describe the same row.
- A tool output was labelled from `game_tool_name()` — `WOOD PICK` — twenty
  pixels under a title that read `WOOD PICKAXE`. The label is now the recipe's
  own tier-qualified name, one name per object per pane.

**Noted, not changed.** The INVENTORY detail block and the CATALOG type tag
both leave visibly empty panel below them: the detail block is sized for the
tallest thing it can hold (name, stack line, tool line) and the hotbar strip and
`[CRAFT]` button are pinned to the frame instead of floating up. Nothing
overflows and nothing is ragged, so the layout was left alone rather than
churned after the gate.

---

## 7. 240x240 audit (measured, not assumed)

| item | value |
|---|---|
| panel | 232×228 centred (240 panel, 4 px margins) |
| INVENTORY grid | 9×4 cells of 24×26, icon 8×8, count in the cell corner |
| focused name | scale 2 (8 px/char) when it fits, else scale 1 |
| stack line | `<qty>/<cap>` — 99 blocks, 64 materials, straight from `inv_stack_limit` |
| hotbar strip | 9 wells of 22×18: icon, count, slot number, gold focus |
| CATALOG | 8×6 cells of 27×22, page label, `HAVE` + type on the detail line |
| CRAFT | category row, item row, variant row, name + verdict chip, 3×3 preview, `REQUIRED` block, `[CRAFT]` button, hint line |
| hint | one line per pane, ≤ 46 characters (≤ 184 px at 4 px/char) |
| glyphs | the shared 3x5 font: ~4 px/char at scale 1 (hints, counts, `REQUIRED`), 8 px/char at scale 2 (stack name, panel toasts) |
| `REQUIRED` block | stops after the line that would cross `top + height - 30`; the `[CRAFT]` button is pinned to the bottom. Measured on `craft-multi3` (the three-line maximum): text bands at y = 150/160/170, button well at y = 198 — **24 px clear** |

Nothing is drawn below the panel's reserved status line; a live toast takes
that line instead of the hint.

---

## 8. Tests

| test | pins |
|---|---|
| `tests/test_inventory_slots.c` | pool boundaries 0/1/MAX-1/MAX/MAX+1, merge order, kind separation, and the new `inv_transfer` / `inv_swap_slots` / `inv_stack_limit` (empty target, merge to cap, full target, foreign kind, invalid args) |
| `tests/test_inventory_flow.c` **(new)** | the §17 script through `game_update`: open → identify → equip → select by button → live count through the binding → mark/move/split/drop/use → craft refuse → craft tool (equips) → craft block (lands in pool) → full inventory drops the result → save/load of a fragmented pool **and** a fragmented hotbar |
| `tests/test_hotbar.c` | defaults, cycling, `R`-equip binding to a slot index, refusal to bind a material, read-only catalog, save/load |
| `tests/test_game.c` | throw-away through the real input path (`L+A` on the INVENTORY pane) |
| `tests/test_craft_recipe.c` | recipe catalog, consumption, tool tiers, tab cycle `INVENTORY → CATALOG → CRAFT`, and the new overflow rule (full pool → entity; full pool **and** full entity pool → refuse, spending nothing) |
| `tests/test_controls_integration.c` | `L+Y` opens INVENTORY, `SELECT` reaches CATALOG, D-pad down moves the catalog cursor and the selection follows only a stocked entry, `B` closes |
| `tests/playtest_session.c` | scripted session: mark → move → equip through real buttons, close with no mark, and the creative catalog walk reaching every one of the 101 blocks in one full cycle of the 114 entries |

Run: `tests/run.ps1` (fast gate) and `tests/run.ps1 -Deep` (craft, game and
playtest tiers).

---

## 9. The metric

**Yes, with the caveat the project cannot remove from a desk:**

- The whole pool is one screen: 36 visible slots, the count of every stack in
  the cell it belongs to, the focused stack named and quantified underneath,
  and the nine shortcuts that reference them right below. Nothing is hidden
  behind a second screen or a second list.
- The common operations take two presses at most: `A` `A` moves a stack,
  `R` equips it, `A` `L+X` splits it, `L+A` sheds one.
- The catalog is a catalog: it shows everything, changes nothing, and says so
  when a button asks it to.
- Crafting explains itself: `have/need` with ✓/✕ per ingredient and a lit
  `[CRAFT]`, and a full inventory cannot eat the result.
- Nothing can be lost mid-operation: the mark is an index, drops are
  reversible until the entity spawn succeeds, and save/load of a fragmented
  pool + fragmented hotbar is asserted byte for byte.

The open half of the metric is **physical**: font size, contrast and reach at
arm's length on the RG Nano's 1.54" panel. That needs the device run this
repository still lacks (the same gate as the rest of the hardware validation);
the layout numbers above are the ones that run has to confirm.

---

## 10. Not changed

Per the phase's own list: LOD, terrain renderer, world generation, player
physics, mob physics, mob collision, procedural audio, the save format beyond
what the UI needed (nothing — the pane cursors are transient and never
serialized), no tutorial, no recipe discovery, no new craft categories.

Known limits carried forward (documented, not fixed here):

- The hotbar shows **blocks** only: it feeds `selected_block`, and a shortcut
  that cannot be placed would promise something the game cannot do. Materials
  are used from the slot they sit in (`Y` to eat, `L+A` to drop).
- There is no chest/container screen; the furnace is the only container and
  it already has a one-press transfer (`A` on a row).
- Tools live in the single equipped slot, so a crafted tool equips rather than
  stacking in the pool (unchanged from before).
