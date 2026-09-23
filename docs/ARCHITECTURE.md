# Architecture

The first playable slice separates the bounded world simulation, software
renderer and RG Nano Linux framebuffer adapter:

* `src/game/game.c` creates a deterministic 64 x 16 x 64 terrain, handles
  collision-aware movement and edits targeted blocks.
* `src/game/save.c` stores the bounded world and player state under `$HOME` in a
  versioned binary file with a block-data checksum.
* `src/renderer/voxel_renderer.c` loads the original PPM atlas at startup,
  casts one software ray per pixel at 160x160, applies face-specific nearest
  texture sampling and simple directional light, scales to the display, then
  draws a textured hotbar and crosshair.
* `src/platform/rg_nano/fbdev.c` maps the Linux framebuffer and converts RGB
  pixels according to the active channel bitfields.
* `src/main.c` reads Linux evdev events and maps controller keys to game
  actions.

The atlas is 64x32 pixels: eight 16x16 tiles packed into four columns and two
rows. Grass selects separate top, side and dirt-bottom tiles; wood selects a
bark side or end grain; stone, leaves, dirt and planks have their own tiles.
UVs come from the ray/block intersection and use nearest-neighbor sampling.

The compiler emits a static ARM Linux executable using Zig's bundled musl
sysroot. The OPK contains that executable, the runtime atlas, an original
32x32 icon and a FunKey-style `.desktop` entry. This only proves packaging and
cross-compiling; the launch path remains unverified on hardware.

The world is deliberately bounded and stored as one byte per block. Inventory
stacks are byte-sized, and a one-wood-to-four-planks recipe is implemented. The
game still has no chunk streaming, entities or audio. The internal resolution
can be adjusted without changing world simulation.
