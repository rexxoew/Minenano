# Roadmap

1. **Bootstrap — built locally:** static ARM executable, framebuffer/evdev
   adapter, OPK packaging, archive checks, launcher metadata and icon are
   present. Device launch and ABI compatibility are pending.
2. **Playable software slice — implemented:** bounded procedural voxel world,
   movement, aiming, raycast mining/placement, inventory, basic crafting and
   save/load. The host logic checks pass; physical controls remain unverified.
3. **World — partial:** terrain and bounded persistence work; chunk streaming,
   larger worlds and broader save compatibility remain.
4. **Texture milestone — implemented locally:** generated original 16x16 tiles,
   per-face UVs, startup PPM loading, a 240x240 screenshot and a four-resolution
   host benchmark are in place. The atlas is part of the OPK.
5. **Device validation and profiling — pending:** first confirm boot, input,
   framebuffer, save path and stability on RG Nano; then measure resolution,
   FPS and memory there. No additional gameplay is planned before those checks.

Each milestone must be built and tried on hardware before its status is marked
complete. The project does not claim a Minecraft Beta 1.7.3 implementation.
