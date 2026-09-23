# Roadmap

1. **Bootstrap:** framebuffer initialization, controller input, ARM executable,
   OPK packaging, format validation. (Local build/package checks pass; device
   validation remains pending.)
2. **Playable slice:** original voxel grid, camera/player movement, exposed-face
   mesh, block removal/placement, compact save file.
3. **World:** bounded procedural terrain and block persistence are present;
   add chunk streaming and larger-world saves.
4. **Game systems:** inventory, crafting, entities, audio and options.
5. **Optimization:** profile on the RG Nano; tune internal resolution, chunk
   radius, texture format, memory and frame pacing from measurements.

Each milestone must be built and tried on hardware before its status is marked
complete. The project does not claim a Minecraft Beta 1.7.3 implementation.
