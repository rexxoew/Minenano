# Pinned build tool

`zig-windows-x86_64-0.13.0.zip` is the upstream Zig 0.13.0 Windows x86_64
distribution. The project reports and existing release settings pin Zig 0.13.0
for the ARMv7 musl build. The archive contains Zig's upstream `LICENSE`.

SHA-256: `5516f53f20da44aedb263b94b39478fcb0c5959b12b5067f6f0dfa9f91b6dea0`.

Extract the archive into the ignored repository `toolchain/` directory with:

```powershell
.\tools\setup.ps1
```

Then run the normal build from an MSYS2 shell with Python 3 and `squashfs-tools`
available. `scripts/build.sh` finds the extracted local Zig automatically. The
OPK script accepts `PYTHON=/path/to/python3` when the executable is not named
`python3` on the build host.

Upstream release: <https://ziglang.org/download/0.13.0/>
