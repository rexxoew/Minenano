# Crafting recipes currently in Minenano

## How the interface works

> **Corrected 2026-09-28.** This section described the interface as it was
> before the inventory rework: Select used to open the browser only at a
> crafting table and to craft a code-chosen recipe away from one. Both of those
> are gone, and the description below is the current behaviour. The recipe
> counts and the full catalog are audited in `docs/RECIPE_AUDIT_REPORT.md`.

The inventory screen has three panes — INVENTORY (the 36-slot pool with the
hotbar strip below it), CATALOG (read-only: every block and material in
placement order with its `HAVE` count) and CRAFT — and the CRAFT pane is the
recipe browser. It is **result-oriented and categorized** (the Legacy
Console arrangement, re-implemented from its principles): a category tab row,
the item (a variant group such as PICKAXE or SLAB), the variants of that item
(the tool tiers, or the block materials), then the selected recipe on a 3×3
grid with the output, ingredient counts and a READY/MISSING verdict. **Every
recipe is listed from the start** — nothing is unlocked or hidden — and only
the availability changes: the recipe stays visible and the craft is refused
when the materials are missing. Controls:

- Y: open or close the inventory.
- Select: cycle INVENTORY → CATALOG → CRAFT; with the inventory closed, open
  it (on the CRAFT pane when a crafting table is targeted, otherwise on the
  recipe pane for browsing — it never auto-crafts).
- D-pad up/down: select the previous/next **item** in the category.
- D-pad left/right: change the **category** (TOOLS, WEAPONS, BUILDING,
  UTILITY, MATERIALS).
- L + D-pad left/right: select the previous/next **variant** of the item.
- A: craft one result when the materials and output capacity allow it.
- B: close.

The categories and groups are derived from the recipe table at runtime
(`game_craft_category_*` / `game_craft_group_*` in `game.c`), so adding a recipe
never means editing the UI, and no recipe list is duplicated.

Standing at a crafting table and tapping Select opens the same screen on the
same pane — there is one recipe browser in the program, not two.

This recipe-first browser keeps crafting usable with the RG Nano's limited
buttons. It is **not** a manual crafting grid: players cannot move items between
individual slots, and there is no grid state in the game at all. `CraftRecipe`
carries a `pattern` for the picture only; the craft reads `ingredients[]` and
never `pattern[]`. A targeted furnace still opens its own interface.

## Recipes available in the browser

**The catalog is 54 recipes**: the thirteen below plus the browser set, the
slabs/buttons/rails expansion, the three 2x2 essentials (planks, sticks,
crafting table) rescued from the retired Select quick-craft, and the farming
set (bread plus one hoe per tier). The table below
is the original thirteen, kept
because it is the design record the audit checks the implementation against —
`tests/test_recipe_catalog.c` transcribes this table and compares it cell by
cell. For all 54, with the full audit matrix, see
`docs/RECIPE_AUDIT_REPORT.md`.

`P` = planks, `C` = cobblestone, `I` = iron ingot, `D` = diamond, `S` = stick,
`K` = coal, `.` = empty. Patterns are shown top row first. The game consumes the
listed ingredients and produces the listed output.

| Result | 3×3 pattern | Ingredients | Output |
|---|---|---|---:|
| Furnace | `CCC / C.C / CCC` | 8 cobblestone | 1 |
| Chest | `PPP / P.P / PPP` | 8 planks | 1 |
| Torches | `... / .K. / .S.` | 1 coal, 1 stick | 4 |
| Wood stairs | `P.. / PP. / PPP` | 6 planks | 4 |
| Cobblestone stairs | `C.. / CC. / CCC` | 6 cobblestone | 4 |
| Fence | `... / SSS / SSS` | 6 sticks | 2 |
| Ladder | `S.S / SSS / S.S` | 7 sticks | 3 |
| Trapdoor | `PPP / PPP / ...` | 6 planks | 2 (unconfirmed) |
| Wooden door | `PP. / PP. / PP.` | 6 planks | 3 |
| Wood pickaxe | `PPP / .S. / .S.` | 3 planks, 2 sticks | 1 |
| Stone pickaxe | `CCC / .S. / .S.` | 3 cobblestone, 2 sticks | 1 |
| Iron pickaxe | `III / .S. / .S.` | 3 iron ingots, 2 sticks | 1 |
| Diamond pickaxe | `DDD / .S. / .S.` | 3 diamonds, 2 sticks | 1 |

The implemented trapdoor output is 2. This count has **not** been confirmed
against an exact Beta 1.7.3 client. Do not treat it as a verified historical
fact until tested there.

The browser currently yields 3 wooden doors.

### Farming set (new)

Wheat grows from seeds planted on tilled soil (see the farming rules in
`src/game/farming.h`); bread needs no furnace.

| Result | 3×3 pattern | Ingredients | Output |
|---|---|---|---:|
| Bread | `... / WWW / ...` | 3 wheat | 1 |
| Wood hoe | `MM. / .S. / .S.` | 2 planks, 2 sticks | 1 |
| Stone hoe | `MM. / .S. / .S.` | 2 cobblestone, 2 sticks | 1 |
| Iron hoe | `MM. / .S. / .S.` | 2 iron ingots, 2 sticks | 1 |
| Diamond hoe | `MM. / .S. / .S.` | 2 diamonds, 2 sticks | 1 |

`M` = the tier material, `W` = wheat, `S` = stick, `.` = empty.

## Historical source and confidence

The closest contemporary source found for the recipe shapes is a [Minecraft
Forum crafting guide posted July 3, 2011](https://www.minecraftforum.net/forums/minecraft-java-edition/survival-mode/234338-crafting-help).
It identifies itself as a Beta 1.7.2 guide and documents the 2×2 inventory
grid, 3×3 crafting-table requirement, basic blocks, tools and weapons. It is a
nearby historical reference, but it does not prove every detail for Beta 1.7.3.
In particular, outputs for trapdoors and doors should be checked in the exact
target client. Modern recipe pages may show later output counts and are not a
reliable substitute for that check.

The current Minenano recipe table is therefore an implementation snapshot, not
a claim that the full Beta recipe registry is present or that every quantity
has already been source-verified for 1.7.3.
