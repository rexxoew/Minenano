# SwedenMC baseline review

* **Repository:** https://github.com/KazuOfficial/swedenmc
* **Reviewed revision:** `544bc178b9ff26ab4920539eab2bf67f8e63a5b0`
* **Revision date:** 2026-05-15
* **Retrieved:** 2026-09-23, shallow clone under ignored `build/reference/`.
* **License:** no standalone license file or repository license grant was
  present in the reviewed checkout. Its README describes the project as a
  translation from decompiled Minecraft Java source. Redistribution rights
  therefore remain unresolved.
* **Build status:** not attempted. The checked-in Makefile depends on Clang,
  CMake, GLFW, OpenGL/bgfx, minizip, zlib and curl, and its listed ARM target is
  ARM64 rather than this project's ARMv7 Linux target.
* **Decision:** reference only. No SwedenMC code, assets or submodules are
  copied into minenano or its OPK. The current project is an original voxel
  prototype under the repository's MIT license.

The local reference clone is intentionally ignored by Git and is not required
to reproduce the minenano build.
