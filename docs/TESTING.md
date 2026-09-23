# Testing

The automated release script checks that:

1. Zig produces a 32-bit ARM ELF executable.
2. `mksquashfs` produces a gzip-compressed SquashFS archive.
3. `unsquashfs` reads and extracts the OPK.
4. The executable, PPM atlas, PNG icon and `.desktop` entry are present.
5. The desktop metadata ends with a blank line required by the FunKey SDK
   tutorial.

Game-logic checks cover world initialization and bedrock protection, movement,
aiming, mining, inventory changes, placement, block selection, the wood-to-plank
recipe, and save/load round trips. Run `./tests/run.ps1` on Windows or
`./tests/run.sh` on Linux. `./tests/render-preview.ps1` builds the software
renderer for the host, loads the packaged-format atlas and writes a 240x240
preview image. `./tests/benchmark-renderer.ps1` measures the textured renderer
at four internal resolutions on the PC, with a simulated 240x240 framebuffer.

On 2026-09-23, the game-logic checks, renderer preview, ARM release build and OPK
verification passed. `readelf` confirmed ELF32 ARM, EABI5 hard-float, Cortex-A7,
VFPv4 and NEON attributes; the binary has no `PT_INTERP` segment. The verifier
also checks executable permission, launcher target, icon and desktop metadata.

No RG Nano or emulator is available in this workspace. Device boot, actual
input mapping, framebuffer rendering, save paths, FPS and peak RAM remain NOT
RUN / NOT MEASURED. A successful host preview and valid OPK are not device
validation.
