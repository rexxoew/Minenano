# Inventory and crafting: one screen, three panes

**Status:** implemented. Crafting is no longer a key that acts by itself and no
longer a separate screen; the inventory is one panel with BLOCKS / ITEMS / CRAFT
panes, and the crafting table opens the same screen on its CRAFT pane.

---

## 1. What was wrong

Three separate problems, all of them visible on a 240x240 panel.

**The inventory panel was 235 of the 240 pixels tall.** `draw_inventory` sized
itself as `43 + 6*18 + 84` and spent the bottom 84 pixels on a block name, the
tool, four lines of material counters and a control hint. The counters were two
per line with abbreviated names — `COAL 21 DIA 03`, `RED 08 LAP 00` — because
full names did not fit. That is where the height went and why the grid cells
were 25x18.

**SELECT crafted by itself.** `game_update`'s `INPUT_CRAFT` handler ended with:

```c
game_notify(game, game_craft(game) ? STATUS_CRAFTED : STATUS_NEED_MATERIALS);
```

If the player was not looking at a crafting table or a furnace, the button
crafted whatever `game_craft` chose — one recipe picked by the code, with no way
to see the other forty-five. A button that both opens a screen and acts inside
it, and a second code path that acts without a screen at all.

**The crafting screen was its own panel** (`draw_crafting`, 212x152) with a
"CRAFTING TABLE" title and its own copy of the pattern grid, the output slot and
the cost list. Crafting was reachable only by standing at a table.

## 2. What it is now

One function draws the screen — `draw_inventory_screen` — and both entry points
go through it, so the table screen and the inventory's craft pane cannot drift
apart. `draw_crafting` is now three lines:

```c
static void draw_crafting(Fbdev *fb, const Game *game) {
    draw_inventory_screen(fb, game, INVENTORY_TAB_CRAFT);
}
```

The tab bar replaces the old "INVENTORY" title instead of sitting under it: a
title line costs a whole row of content, and the lit tab already names the pane.

| pane | content |
|---|---|
| **BLOCKS** | the placement grid, 8x6 per page, cells now 28x22 instead of 25x18; below it the selected block in the large font plus the tool that mines it, plus the nine assignable hotbar slots with the focused slot in gold (underline = holds the selection) |
| **ITEMS** | the eight materials, one entry each with the icon the recipe browser already uses, the full name and the count; dimmed at zero |
| **CRAFT** | the recipe browser: pattern grid, output, per-ingredient have/need, and a READY / NEED ITEMS verdict |

### Controls

| button | effect |
|---|---|
| **Y** | open / close the inventory |
| **D-pad** | move; on BLOCKS, up/down browses the catalog (±8, plain left/right ±1) and held-L left/right (or `-`/`=`) walks the nine hotbar slots; on CRAFT, up/down walks recipes and left/right jumps a page |
| **SELECT** | cycle BLOCKS -> ITEMS -> CRAFT while the inventory is open; when it is closed, open the inventory on CRAFT |
| **A** | craft the selected recipe (CRAFT pane only); on BLOCKS, pin the cursor's block into the focused hotbar slot (survival needs stock) |
| **B** | close |

SELECT keeps its old muscle memory — standing at a table and pressing it still
gets to the recipes — but it no longer crafts anything, and crafting no longer
needs the table. That is a balance change and it was chosen deliberately: the
recipe browser is now reachable from anywhere.

`crafting_open` still exists and still means "the recipe browser is showing", so
`tests/playtest_session.c`'s assertions about SELECT at a table and B to close
are unchanged.

## 3. Screenshots

`tests/render_preview.c` gained three overlay names so the panes can be captured
the same way every other screen is:

```text
./build/render_preview.exe build/tab-inventory.ppm assets/minenano-atlas.ppm \
    0.0 -0.18 0.35 inventory 0 -1 -1 -1 -1 0 240 -1
# and `items`, and `craft`
```

The `craft` and `crafting` overlays render **byte-identical** images — the hash
is the same — which is the check that the table screen and the inventory's craft
pane really are one screen.

## 4. What was checked

- `tests/test_controls_integration.c` — *"RG Nano menu and inventory input
  integration checks passed"*.
- `tests/test_game.c`, `test_renderer.c`, `test_input_tap_hold.c`,
  `test_input_map.c` — pass. The renderer test's section-face skip still reports
  0 budget burns.
- `tests/test_hotbar.c` — defaults, cycling (skip-empties in survival),
  pinning incl. refusal without stock, save/load roundtrip of a custom
  hotbar.
- ARMv7 release build (`zig cc -target arm-linux-musleabihf -mcpu=cortex_a7
  -O2 -DNDEBUG ... -Wall -Wextra`) is clean.
- The three panes captured and inspected; `items` and `inventory` differ, `craft`
  and `crafting` do not.

**Not done:** the whole `tests/run.ps1` suite could not be run to completion in
this environment — it stops on a sandbox hook that refuses to delete
`build/tests/minenano-cave-test`, not on a failing check. Everything up to that
point passed, and the tests that touch this change were run individually.
