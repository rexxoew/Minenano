# Final report - current milestone

**STATUS: PARCIAL — SAVE V11, FORNALHA, DROPS DE MINERAÇÃO E NAVEGADOR DE RECEITAS IMPLEMENTADOS NO CÓDIGO.**
O estado atual inclui catálogo nominal de 97 IDs que mapeiam os IDs Beta 0–96,
picaretas de madeira/pedra/ferro/diamante e uma fornalha contextual que salva até
16 registros esparsos. Save v11 acrescenta flint como material e migra v5–v10.
A suíte automatizada local de lógica/mundo/colisão, céu, smoke do renderer,
eventos físicos e integração menu/inventário passou nesta rodada. O atlas agora
tem tiles direcionais para blocos Beta comuns; o executável ARM e o OPK v11
foram reconstruídos e verificados. O dispositivo RG Nano não foi testado.

* **Executável ARM:** `build/armv7/minenano` (110.960 bytes; SHA-256
  `a47a7ef35ee3de3d87e1f0ae552e8f3d3af1d733c1dfd3a328bb1b681c8a1faf`).
* **OPK:** `dist/minenano.opk` (110.592 bytes; SHA-256
  `f85612226d2073d0711c3cc0f386241a5143f0d003082e09ebdbbb0cea6d689b`).
  O mesmo checksum está em `dist/SHA256SUMS.txt`.
* **Capturas desta revisão (renderização de host, 240×240):** mundo em
  `docs/images/minenano-progress-world-current.png` e inventário em
  `docs/images/minenano-progress-inventory-current.png`; faces de blocos em
  `docs/images/minenano-progress-face-textures.png`. Elas confirmam a
  apresentação atual do renderer, não substituem capturas do RG Nano físico.
* **Base:** original bounded voxel prototype. SwedenMC was reviewed at
  `544bc178b9ff26ab4920539eab2bf67f8e63a5b0` but not built or imported because
  its decompiled-source origin and missing redistribution license leave rights
  unresolved. See [`BASELINE.md`](BASELINE.md) and
  [`CODEBASE_RESEARCH.md`](CODEBASE_RESEARCH.md).
* **Project license:** MIT. No Minecraft code or proprietary game assets are
  included.
* **Toolchain:** Zig 0.13.0, target `arm-linux-musleabihf`, static link,
  `-mcpu=cortex_a7`, `-O2 -fno-math-errno -ffp-contract=fast`, stripped.
  `readelf` reports ELF32 ARM, EABI5 hard-float, VFPv4 and NEON attributes, with
  no `PT_INTERP`. The target OS ABI has not been confirmed on the device.
* **Renderer / resolution:** original CPU voxel ray caster with 97 base block
  tiles and 13 face-detail tiles in an original 16x16-per-tile atlas (now 128x256 RGBA / PAM P7 with cutout and crack stages).
  Face-based UVs, nearest sampling,
  directional face light and a distance haze. The internal resolution is a
  **runtime** setting and the release default is **native 240x240**, written
  straight into the framebuffer back buffer. `RENDER SIZE: AUTO` in the pause
  menu adapts along 240 / 200 / 176 / 160 to hold the frame budget. No chunk
  streaming.
* **World / render distance:** bounded procedural 128x48x128 blocks (768 KB, heap
  allocated) generated from a 32-bit seed: continents and seas with a walkable
  shoreline, sand beaches with sandstone, hills, 3D-noise caves, deterministic
  veins of coal, iron, gold, lapis, redstone and diamond, and jittered trees.
  The ray traversal limit is 30 grid steps, matched to the haze distance.
* **Controls:** Nintendo diamond orientation: X (top) looks up, B (bottom)
  looks down, Y (left) looks left and A (right) looks right. D-pad up/down
  moves forward/back; left/right strafes. **Hold R to mine** and **hold L+X to
  place**, both with auto-repeat. Hold L+A to jump, L+B to sprint, L+Y for the
  inventory and L+left/right to cycle the hotbar. Start opens a **navigable pause
  menu** (resume, save, load, new world, invert Y, invert X, sensitivity, render
  size, FPS limit, quit), where A activates or changes a value and B resumes.
  Select opens a targeted furnace/crafting table or quick-crafts 2x2 essentials
  elsewhere; Select+L/R remains reserved for firmware shortcuts. At the table,
  D-pad browses 3x3 recipes and A crafts; held directions repeat after a short
  delay in menus and modal screens. In the furnace, D-pad selects
  input/fuel/output, A transfers and B closes. F5/F9 save/load on
  a keyboard; desktop P/E place/open inventory. Input tracks evdev sources
  separately and recovers from `SYN_DROPPED`; physical mapping still needs testing.
* **Features:** movement with terrain collision, step-up, ceiling clearance and
  overhangs; jump/gravity; non-solid water with swimming and an underwater tint;
  aiming with a target-block outline; mining and placing; stone dropping as
  cobblestone; a 9-slot hotbar and paginated browser for the wider placeable
  block catalog; separate material/stick counters; quick recipes for planks,
  sticks, table and sandstone; a contextual 3x3 browser with 13 recipes for
  furnace, storage, building blocks, torches and pickaxes; iron/gold smelting; tier-gated mining
  drops including Beta-era grass, glass, gravel and leaf rules; autosave; and
  version 11 save/load with chunked RLE, atomic replacement and integrity
  checks. Up to 16 sparse furnace inventories persist. Versions 5–9 migrate
  with empty furnace state; v5–v10 migrate with empty flint. The full Beta crafting grid, remaining
  item recipes and faithful behavior for the block catalog remain unfinished.
  The world has a
  20-minute day/night cycle, original pixel
  clouds, a square sun, crescent moon, stars and changing face light/fog. No title
  screen, entities, audio or multiplayer.
* **Memory:** about 1.39 MB of source-level game, atlas, renderer and framebuffer
  buffers at 240x240 (about 1.10 MB at the native path, where the staging buffer
  is untouched). Save loading temporarily adds 768 KiB for validation before
  replacing the active world. Peak RAM is unknown; this estimate is not an
  on-device measurement.
  See [`MEMORY.md`](MEMORY.md).
* **FPS:** RG Nano performance is NOT MEASURED. Across the four sky phases on
  Windows, the 1,000-frame median ranges were 2.945-3.055 / 2.150-2.194 /
  1.708-1.741 / 1.442-1.466 ms at 240/200/176/160, respectively. The median is
  about 5-10% above the pre-sky measurements; P95 varied substantially between
  host runs, so the planned P95 limit is not conclusively verified. These desktop
  results do not establish whether the 30 FPS target is met on the handheld.
* **Validation:** `tests/run.ps1` passed game/world/collision, sky, normalized
  key mapping, extracted evdev event, and menu/inventory integration checks,
  including furnace progression, v9/v10-to-v11 migration, save/restore,
  autosave, furnace loot safety, recipe-browser navigation/crafting,
  quick-craft scope, menu repeat, inventory selection, mining drop rolls,
  corrupt-save rollback, RG Nano key mapping, and evdev aggregation/recovery.
  240x240 crafting and inventory previews were built and
  visually inspected. `verify-opk.ps1` confirmed package contents and ARM ELF; the handheld itself
  was not available.
* **RG Nano test:** NO - no physical device or emulator was available. The OPK
  has not been launched; framebuffer access, controls, the writable save
  directory, runtime ABI, stability and FPS remain unverified.
* **Build:** `./build-release.ps1` on Windows or `./build-release.sh` on Linux.
* **Install:** copy `dist/minenano.opk` to a top-level folder on the device SD
  card and launch it through the firmware's OPK launcher. Firmware-specific
  behavior is documented in [`PORTING.md`](PORTING.md). If the save does not
  persist, point `MINENANO_SAVE_DIR` at a writable SD card directory.

See [`LIMITATIONS.md`](LIMITATIONS.md) for remaining work and
[`CHANGELOG.md`](CHANGELOG.md) for what changed in this milestone. Update this
report with measured results only after running the package on the target device.
