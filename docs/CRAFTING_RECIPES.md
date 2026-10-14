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

**The catalog is 105 recipes**: the thirteen below plus the browser set, the
slabs/buttons/rails expansion, the three 2x2 essentials (planks, sticks,
crafting table) rescued from the retired Select quick-craft, the farming set
(bread plus one hoe per tier), the survival set (bucket, bow, arrow, bed,
chest pieces, flint and steel), the completion batch (leather and diamond
armor, the redstone family, the pumpkin light), the gold/TNT batch (gold
armor, TNT), the tool/food/material batch (gold tools, brick and snow blocks,
paper, sugar, book, bowl, stew, cake, golden apple, dyes, wool, bookshelf,
species planks) and the vehicle/piston batch (pistons, minecart, boat). The table below
is the original thirteen, kept
because it is the design record the audit checks the implementation against —
`tests/test_recipe_catalog.c` transcribes this table and compares it cell by
cell. For all 105, with the full audit matrix, see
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

### Armor completion, redstone family and the pumpkin light (new)

This batch closes the recipes whose ingredients the world already yields and
whose outputs the program already implements: the leather and diamond armor
pieces join the iron set that was already complete (same shapes, same defense
and durability tables), the dispenser, repeater and detector rail join the
levers, plates, buttons and rails the browser already had, and the jack
o'lantern joins the torch. In the table below, `L` = leather, `D` = diamond,
`C` = cobblestone, `W` = bow, `S` = stone, `T` = redstone torch, `R` =
redstone dust, `I` = iron ingot, `E` = stone pressure plate, `J` = pumpkin,
`.` = empty.

| Result | 3×3 pattern | Ingredients | Output |
|---|---|---|---:|
| Leather helmet | `LLL / L.L / ...` | 5 leather | 1 |
| Leather leggings | `LLL / L.L / L.L` | 7 leather | 1 |
| Leather boots | `... / L.L / L.L` | 4 leather | 1 |
| Diamond helmet | `DDD / D.D / ...` | 5 diamonds | 1 |
| Diamond leggings | `DDD / D.D / D.D` | 7 diamonds | 1 |
| Diamond boots | `... / D.D / D.D` | 4 diamonds | 1 |
| Dispenser | `CCC / CWC / CRC` | 7 cobblestone, 1 bow, 1 redstone dust | 1 |
| Redstone repeater | `... / TRT / SSS` | 3 stone, 2 redstone torches, 1 redstone dust | 1 |
| Detector rail | `I.I / IEI / IRI` | 6 iron ingots, 1 stone pressure plate, 1 redstone dust | 6 |
| Jack o'lantern | `.J. / .T. / ...` | 1 pumpkin, 1 torch | 1 |

The shapes and quantities were checked against published recipe references
(DigMinecraft's recipe pages, and the Minecraft Wiki's Beta 1.5 page for the
detector-rail ingredients, which is where the recipe entered the game). As with
the rest of this document, an exact Beta 1.7.3 client remains the final
confirmation; the detector rail's yield of 6 and the pumpkin-over-torch shape
are the two entries worth re-checking there first.

### Gold armor and TNT (new)

This batch closes the last Beta armor material and the block that had been
placeable-but-inert since the catalog landed. Gold carries the era's defense
(helmet 2, chestplate 5, leggings 3, boots 1) and durability
(77/112/105/91), between leather and iron the way the era had it. TNT uses
the era's checkerboard (5 sulphur + 4 sand); flint and steel lights it, the
fuse runs four seconds and the blast tears like the creeper's, chaining
neighbour TNT instead of erasing it. In the table below, `G` = gold ingot,
`U` = sulphur, `N` = sand, `.` = empty.

| Result | 3×3 pattern | Ingredients | Output |
|---|---|---|---:|
| Gold helmet | `GGG / G.G / ...` | 5 gold ingots | 1 |
| Gold chestplate | `G.G / GGG / GGG` | 8 gold ingots | 1 |
| Gold leggings | `GGG / G.G / G.G` | 7 gold ingots | 1 |
| Gold boots | `... / G.G / G.G` | 4 gold ingots | 1 |
| TNT | `UNU / NUN / UNU` | 5 sulphur, 4 sand | 1 |

Flint and steel itself is 1 flint + 1 iron ingot (shapeless pair, top row).
Proof for the whole batch: `tests/test_recipe_catalog.c` (105 rows) and
`tests/test_tnt.c` (fuse, hole, refusal, cancel, chain).

### Gold tools and the food/material chain (new)

Gold tools are the era's fast, frail tier (12x, 33 uses) in the same shapes
as every other tier. The rest closes obtainability gaps: brick and snow
blocks from their drops, charcoal from logs (and charcoal burns), paper and
sugar from cane, books from paper and leather, bowls from planks, stew from
bowl and both mushrooms (the bowl comes back), cake from milk, sugar, egg
and wheat (six slices, the catalog's only four-ingredient recipe), the notch
apple from an apple ringed in gold blocks, dyes from rose, dandelion and
bone, wool from string, and the shelf from planks and books. Cactus greens
in the furnace, not on the bench. In the table below, `G` = gold ingot,
`S` = stick, `R` = brick/snowball as named, `C` = cane, `P` = paper,
`L` = leather, `W` = planks, `M` = mushroom, `K` = milk, `U` = sugar,
`E` = egg, `H` = wheat, `A` = apple, `O` = gold block, `F` = flower,
`N` = bone, `T` = string, `B` = book, `.` = empty.

| Result | 3×3 pattern | Ingredients | Output |
|---|---|---|---:|
| Gold pickaxe | `GGG / .S. / .S.` | 3 gold ingots, 2 sticks | 1 |
| Gold axe | `GG. / GS. / .S.` | 3 gold ingots, 2 sticks | 1 |
| Gold shovel | `.G. / .S. / .S.` | 1 gold ingot, 2 sticks | 1 |
| Gold sword | `.G. / .G. / .S.` | 2 gold ingots, 1 stick | 1 |
| Gold hoe | `GG. / .S. / .S.` | 2 gold ingots, 2 sticks | 1 |
| Brick block | `RR. / RR. / ...` | 4 bricks | 1 |
| Snow block | `RR. / RR. / ...` | 4 snowballs | 1 |
| Paper x3 | `CCC / ... / ...` | 3 cane | 3 |
| Sugar | `C.. / ... / ...` | 1 cane | 1 |
| Book | `... / PPP / .L.` | 3 paper, 1 leather | 1 |
| Bowl | `... / W.W / .W.` | 3 planks | 1 |
| Stew | `... / BMM / ...` | 1 bowl, 2 mushrooms | 1 |
| Cake | `KKK / UEU / HHH` | 3 milk, 2 sugar, 1 egg, 3 wheat | 1 |
| Golden apple | `OOO / OAO / OOO` | 1 apple, 8 gold blocks | 1 |
| Rose red | `.F. / ... / ...` | 1 rose | 1 |
| Dandelion yellow | `.F. / ... / ...` | 1 dandelion | 1 |
| Bonemeal x3 | `.N. / ... / ...` | 1 bone | 3 |
| Wool | `TT. / TT. / ...` | 4 string | 1 |
| Bookshelf | `WWW / BBB / WWW` | 6 planks, 3 books | 1 |
| Birch planks x4 | `W.. / ... / ...` | 1 birch log | 4 |
| Spruce planks x4 | `W.. / ... / ...` | 1 spruce log | 4 |

### Pistons and rideables (new)

Pistons were placeable but never obtainable; slimeballs finally have a job
in the sticky variant. Carts want five ingots in a U, boats five planks.
Proof: `tests/test_vehicles.c` (place, board, ride, detector, sail, shatter).

| Result | 3×3 pattern | Ingredients | Output |
|---|---|---|---:|
| Piston | `WWW / CIC / CRC` | 3 planks, 4 cobble, 1 iron, 1 dust | 1 |
| Sticky piston | `P.. / .S. / ...` | 1 piston, 1 slimeball | 1 |
| Minecart | `I.I / III / ...` | 5 iron ingots | 1 |
| Boat | `W.W / WWW / ...` | 5 planks | 1 |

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
