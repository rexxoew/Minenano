# CRAFT 49/49 — auditoria definitiva

**Status: AUDITADO 49/49. Sistema de craft + 3 receitas 2x2 resgatadas do
quick-craft aposentado + output material (primeiro uso) + UI de pinagem.
Renderer/LOD/worldgen/streaming intocados (só pinos de HUD do inventário);
persistência só com tail opcional; input só no binding do Select.**

**Resultado: 49 enums ↔ 49 entradas, 49/49 identidades, 49/49 pelo
gameplay, 0 órfãos, 0 duplicatas, conservação total.**

## 1. Matriz (gerada pelo executável: `test_recipe_catalog --matrix`)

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

| 45 | CRAFT_RECIPE_POWERED_RAIL | 45 | POWERED RAIL x6 | POWERED RAIL x6 | GOLD INGOT x6 + STICK x1 + REDSTONE x1 | POWERED RAIL x6 | PASS |
| 46 | CRAFT_RECIPE_PLANKS | 46 | PLANKS x4 | PLANKS x4 | WOOD x1 | PLANKS x4 | PASS |
| 47 | CRAFT_RECIPE_STICK | 47 | STICK x4 | STICK x4 | PLANKS x2 | STICK x4 | PASS |
| 48 | CRAFT_RECIPE_CRAFTING_TABLE | 48 | CRAFTING TABLE | CRAFTING TABLE | PLANKS x4 | CRAFTING TABLE x1 | PASS |

## 2. Provas (suíte, exit 0)

- `test_recipe_catalog`: 49/49 enum→tabela (`SNAPSHOT[i].enum_value == i`),
  snapshot campo-a-campo, doc `CRAFTING_RECIPES.md` célula-a-célula,
  identidade de tools pelo nome, " xN", sem duplicatas, outputs
  placeable, índices fora da faixa recusados — 3782 checks, 0 falhas.
- `test_craft_recipe`: 49/49 pelo gameplay (`can` + `craft` + output +
  `state_revision`), consumo exato, falta recusa sem consumir,
  multi-output, esgotamento, inventário cheio, tools (equipa/upgrade/
  sem downgrade), navegação do browser via `game_update`, Select abre o
  browser sem fabricar (§13), sujeira de estado, save/load roundtrip —
  mais **conservação 49/49** (estoque exato, nada perdido, nada
  duplicado), tudo verde.
- `test_game.c`: pickaxe pelo caminho real (via `CRAFT_RECIPE_PLANKS`).
- `test_hotbar.c`: defaults, ciclo, pinagem, roundtrip de save.

## 3. Proteção futura (dupla, não só asserts)

- Build-time: `_Static_assert` de contagem + **output das 49 linhas**
  (`src/game/game.c`); inserção/remoção/reordem que esquecer `game.h`
  quebra o build.
- Suite: snapshot integral + bidirecional em `test_recipe_catalog`
  (registrado em `tests/run.ps1`/`run.sh`); qualquer edição não
  espelhada falha.

## 4. Arquivos alterados

- `src/game/game.h`: +3 enums (append-only), campos `hotbar[9]` +
  `hotbar_index`, decls `game_hotbar_*`; removido `game_craft`.
- `src/game/game.c`: +3 receitas, asserts 46→49, output `RECIPE_MATERIAL`
  em `can`/`craft`, removido `game_craft()` (binding do Select removido
  junto), hotbar atribuível + pinagem no pane BLOCKS, Select abre o
  browser sem fabricar.
- `src/game/save.c`: tail `hotbar[9]+hotbar_index` (opcional, default
  na falta).
- `src/platform/rg_nano/input_events.c`: `M` aciona a máquina L.
- `src/renderer/voxel_renderer.c`: HUD usa `game->hotbar`, strip de
  slots + hint no pane BLOCKS, output material no pane CRAFT.
- `tests/`: `test_hotbar.c` (novo), conservação 49/49 + §13 Select,
  snapshot +3, `test_game` sem `game_craft`, asserts M no tap/hold,
  playtest reescrito para o fluxo browser.
- `docs/`: este arquivo (matriz do executável), `CONTROLS.md`,
  `INVENTORY_CRAFT_UI.md`, `CRAFTING_RECIPES.md` (49).

Sem grid manual, sem colocação de ingredientes:
recipe → ingredients → craft → output, como antes.

CRAFT 49/49 AUDITADO — INPUT/INVENTÁRIO REFORMADOS JUNTO.
