# Codebase research (initial)

| Candidate | Language / game | Renderer / target | License and reuse status | Decision |
|---|---|---|---|---|
| [SwedenMC](https://github.com/KazuOfficial/swedenmc) | C port of Beta 1.7.3 | Desktop OpenGL 2.1 or bgfx; GLFW; desktop and ARM64 listed | README says translated from decompiled Java source; no redistribution license shown on repository page | Reference only; do not vendor pending rights review |
| [Betrock++](https://github.com/OfficialPixelBrush/BetrockPlusPlus) | C++ from-scratch Beta 1.7.3 reimplementation; current repository describes a server | Cross-platform Windows/Linux; current repository is server-focused | AGPL-3.0; check all contributions and third-party assets before reuse | Strong behavioral/terrain reference; client and RG Nano support are not established |
| [Betamine](https://github.com/sourcehut-mirrors/betamine) | Small Beta 1.7.3 network client in Hare | SDL 3 and OpenGL; needs a server | BSD-3-Clause code, but its scripts fetch official assets | Limited-client reference; not a standalone world/survival base |
| [ClassiCube](https://github.com/ClassiCube/ClassiCube) | C clean-room Minecraft Classic client | Many platforms; OpenGL/Direct3D options | 3-Clause BSD main license, with additional third-party notices and per-file provenance to review | Clean-room and portability reference; wrong game-era/mechanics for the stated goal |
| [TinyGL Evolved](https://github.com/jserv/tinygl) | C99 software OpenGL 1.1 subset | CPU rasterizer, custom framebuffer integration; optional threads | MIT | Candidate renderer; not used in bootstrap |
| [NanoCraft](https://github.com/DankMiimer/nanocraft) | PE 0.8.1 handheld port; user supplies an APK | RG Nano/FunKey S; DrUm78 OS, Mesa llvmpipe to framebuffer | GPL-3.0 wrapper/stack; it does not ship game files | Valuable hardware, kernel-audit and performance reference; not an independent beta-like game |
| [FunKey OS SDK](https://doc.funkey-project.com/developer_guide/tutorials/build_system/build_program_using_sdk/) | ARM cross-compilation SDK | SDL example and OPK packaging | OS/SDK sources include their own licenses | Prefer for firmware-compatible production builds after host/target validation |
| [FunKey SM64 port packaging](https://github.com/FunKey-Project/sm64-port/blob/FunKey/build_opk.sh) | C application port | FunKey OPK via `mksquashfs` | Packaging reference only; no code copied | Confirms practical SquashFS packaging path |
| Other RG Nano / FunKey apps | SM64 and Doom ports show native app examples | OPK and software rendering vary by project | Must review each source independently | Use as build/launcher references only |

## Initial direction

Do not begin with SwedenMC. The current repository instead establishes an
original, dependency-free framebuffer/OPK path. Revisit a game-code base only
after finding an authoritative source repository and a redistributable license
that fits this project. A clean-room voxel slice remains the safe baseline.
The current SwedenMC revision and the reasons it was not built or imported are
recorded in [`BASELINE.md`](BASELINE.md).

## Sources and open questions

The FunKey SDK tutorial specifies an ARM GCC cross toolchain, a 240x240 SDL
example and a `.funkey-s.desktop` file. Anbernic publishes RG Nano specs of
240x240, Cortex-A7 at 1.2 GHz, 64 MB DDR2 and Linux. The RG Nano OS repository
found during research is a FunKey-OS fork, but the exact stock firmware and
toolchain ABI still need on-device confirmation. NanoCraft's upstream README
reports 12–15 FPS for a different, closed-source game path on a physical
device; this is a useful reference, not a minenano benchmark. No minenano FPS
or memory measurements exist.
