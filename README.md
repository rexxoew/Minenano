# minenano

An original, small voxel-game project targeting the Anbernic RG Nano and the
FunKey/OpenDingux application ecosystem. It is not Minecraft and contains no
Minecraft code, official assets, or sounds.

## Current state

The repository currently has a small playable slice: a generated bounded
voxel world, first-person software ray casting, movement, mining, placement,
inventory and save/load. The renderer now loads an original 16x16-tile texture
atlas at startup and samples different tiles for top, side and end faces.
Package verification is local; framebuffer launch and controls are not yet
tested on the handheld. The initial build target is ARMv7-A hard-float and the
Windows host uses Zig for cross-compilation.

## Build

On Windows 11, install Zig and MSYS2. In an MSYS2 UCRT64 shell, install the
SquashFS packer with `pacman -S --needed squashfs-tools`. Then run:

```powershell
./build-release.ps1
```

The release script cross-compiles a static ARM Linux executable, packages it
with the atlas, a 32x32 PNG icon and FunKey desktop metadata, verifies the
SquashFS OPK, and writes `dist/minenano.opk` plus a SHA-256 checksum.
`./build.ps1` builds only the ARM executable. Linux shell wrappers are also
provided under `scripts/` for hosts with Zig and `mksquashfs` installed.

## Texture preview and benchmark

`assets/minenano-atlas.ppm` is a generated 64x32 atlas with eight original
16x16 tiles: grass top/side, dirt, stone, trunk side/end, leaves and planks.
Regenerate it with `python scripts/generate_texture_atlas.py`. Capture a 240x240
showcase view with `./tests/render-preview.ps1 -Yaw 0.9 -Pitch 0.12`. Run
`./tests/benchmark-renderer.ps1` to compare 240, 200, 180 and 160 internal
pixels on the Windows host. Those desktop timings do not predict RG Nano FPS.

![Minenano textured renderer preview at 240x240](docs/images/minenano-preview-240.png)

![Original 16x16-tile atlas enlarged with nearest-neighbor scaling](docs/images/minenano-atlas-8x.png)

The packaged bootstrap uses Linux framebuffer and evdev interfaces directly,
so it does not need extra SDL or audio libraries. That path still needs a
physical-device check before calling it RG Nano compatible.

## Install

Copy `dist/minenano.opk` into a first-level folder on the device SD card, such
as `Applications`, then safely eject the card and launch it from GMenu2X.
Launcher and OS variants can differ; see `docs/PORTING.md`.

## Controls and limitations

Controls: D-pad moves and turns, X/Y aim up/down, A breaks a block, B places a
block, Select changes the block, Mode or F5 saves, Thumb-R or F9 loads, and
Thumb-L or E crafts one wood block into four planks. A six-slot hotbar shows
your available blocks. Saves use `$HOME/.minenano-save` (or the working
directory when `HOME` is unset). The current slice has no entities or audio,
and its frame rate has not been measured on the handheld. See `ROADMAP.md` and
`docs/`.
