# Architecture

The first playable slice separates the bounded world simulation, software
renderer and RG Nano Linux framebuffer adapter:

* `src/game/game.c` creates a deterministic 64 x 16 x 64 terrain, handles
  collision-aware movement and edits targeted blocks.
* `src/game/save.c` stores the bounded world and player state under `$HOME` in a
  versioned binary file with a block-data checksum.
* `src/renderer/voxel_renderer.c` casts one software ray per pixel at
  160x160, scales the image to the display, then draws a hotbar and crosshair.
* `src/platform/rg_nano/fbdev.c` maps the Linux framebuffer and converts RGB
  pixels according to the active channel bitfields.
* `src/main.c` reads Linux evdev events and maps controller keys to game
  actions.

The compiler emits a static ARM Linux executable using Zig's bundled musl
sysroot. The OPK contains that executable, an original 32x32 icon and a
FunKey-style `.desktop` entry. This only proves packaging and cross-compiling;
the launch path remains unverified on hardware.

The world is deliberately bounded and stored as one byte per block. Inventory
stacks are byte-sized, and a one-wood-to-four-planks recipe is implemented. The
game still has no chunk streaming, entities or audio. The internal resolution
can be adjusted without changing world simulation.
