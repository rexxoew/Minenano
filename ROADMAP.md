# Roadmap

1. **Bootstrap — built locally:** static ARM executable, framebuffer/evdev
   adapter, OPK packaging, archive checks, launcher metadata and icon are
   present. Device launch and ABI compatibility are pending.
2. **Playable software slice — implemented:** bounded procedural voxel world,
   movement, aiming, raycast mining/placement, inventory, basic crafting and
   save/load. The host logic checks pass; physical controls remain unverified.
3. **World — partial:** terrain and bounded persistence work; chunk streaming,
   larger worlds and broader save compatibility remain.
4. **Game systems — partial:** one recipe and hotbar exist. Add gravity/jump,
   fuller collision, menu/options, entities and audio.
5. **Device validation and optimization — pending:** first confirm boot, input,
   framebuffer, save path, stability and memory on the RG Nano; then benchmark
   resolution and frame pacing before tuning for FPS.

Each milestone must be built and tried on hardware before its status is marked
complete. The project does not claim a Minecraft Beta 1.7.3 implementation.
