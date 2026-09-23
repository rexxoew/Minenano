# Testing

The automated release script checks that:

1. Zig produces a 32-bit ARM ELF executable.
2. `mksquashfs` produces a gzip-compressed SquashFS archive.
3. `unsquashfs` reads and extracts the OPK.
4. The executable, PNG icon and `.desktop` entry are present.
5. The desktop metadata ends with a blank line required by the FunKey SDK
   tutorial.

Game-logic checks should also cover deterministic world initialization,
movement, bedrock protection, mining, placement, and save/load round trips
before changes to the world update code are accepted. Run `./tests/run.ps1` on
Windows or `./tests/run.sh` on Linux.

The initial validation also requires inspection of the ELF for static
dependencies and a rendering run on RG Nano hardware. Neither physical
hardware nor an emulator is available in the current workspace, so those
checks must remain marked NOT RUN.
