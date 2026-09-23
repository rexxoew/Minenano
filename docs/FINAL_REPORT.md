# Final report — current milestone

**STATUS: PARTIAL** — local prototype, ARM executable and verified OPK are
ready. The handheld runtime and performance have not been verified.

* **Name / OPK:** minenano — `dist/minenano.opk` (36,864 bytes).
  SHA-256: `e273210a6a1ad094ff149c36cb9a9ee1518e5f88eff73108290fbf3b95793024`.
* **Base:** original bounded voxel prototype. SwedenMC was reviewed at
  `544bc178b9ff26ab4920539eab2bf67f8e63a5b0` but not built or imported because
  its decompiled-source origin and missing redistribution license leave rights
  unresolved. See [`BASELINE.md`](BASELINE.md) and
  [`CODEBASE_RESEARCH.md`](CODEBASE_RESEARCH.md).
* **Project license:** MIT. No Minecraft code or proprietary game assets are
  included.
* **Toolchain:** Zig 0.13.0, target `arm-linux-musleabihf`, static link,
  `-mcpu=cortex_a7`, `-O2`, stripped. `readelf` reports ELF32 ARM, EABI5
  hard-float, VFPv4 and NEON attributes, with no `PT_INTERP`. The target OS ABI
  has not been confirmed on the device.
* **Renderer / resolution:** original CPU voxel ray caster with an 8-tile,
  original 16x16-per-tile atlas. It loads the PPM at startup and uses face-based
  UVs, nearest sampling and simple directional light at 160x160 internal
  resolution, scaled to the 240x240 target. No chunk streaming, TinyGL, FPS
  counter or runtime resolution setting.
* **World / render distance:** bounded procedural 64x16x64 blocks. There is no
  chunk-radius setting; the ray traversal limit is 40 grid steps.
* **Controls:** D-pad moves and turns; X/Y aim up/down; A breaks; B places;
  Select cycles available blocks; Thumb-L crafts; Mode saves; Thumb-R loads;
  Start exits. The physical mapping still requires confirmation on the device.
* **Features:** movement with simple terrain collision, aiming, mining, placing,
  six inventory slots, a one-wood-to-four-planks recipe, and versioned save/load.
  No gravity, jumping, menu, entities, audio, multiplayer or chunk saves.
* **Memory:** about 395 KiB of source-level game, atlas, renderer and framebuffer
  buffers at 240x240, before process/runtime overhead and mapped device memory.
  Peak RAM is unknown; this estimate is not an on-device measurement.
* **FPS:** RG Nano performance is NOT MEASURED. On the Windows host, mean
  renderer times were 4.365/2.889/2.292/1.857 ms at internal resolutions
  240/200/180/160, respectively; see [`PERFORMANCE.md`](PERFORMANCE.md).
  These desktop results do not establish whether the 20/25/30 FPS targets are
  met on the handheld.
* **Validation:** game-logic checks, textured host preview and four-resolution
  host benchmark passed. The release build produced a valid SquashFS OPK;
  extraction, atlas, contents, executable mode, desktop target, icon, ELF
  architecture and checksum were verified.
* **RG Nano test:** NO — no physical device or emulator was available. The OPK
  has not been launched; framebuffer access, controls, save path, runtime ABI,
  stability and FPS remain unverified.
* **Build:** `./build-release.ps1` on Windows or `./build-release.sh` on Linux.
* **Install:** copy `dist/minenano.opk` to a top-level folder on the device SD
  card and launch it through the firmware's OPK launcher. Firmware-specific
  behavior is documented in [`PORTING.md`](PORTING.md).

See [`LIMITATIONS.md`](LIMITATIONS.md) for remaining work. Update this report
with measured results only after running the package on the target device.
