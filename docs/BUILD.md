# Build and package

## Windows 11 host

Requirements: Zig 0.13 or newer, Python 3, and MSYS2 `squashfs-tools`.

```powershell
./tests/run.ps1
./build.ps1
./build-opk.ps1
./verify-opk.ps1
./build-release.ps1
```

The checked-in `build-release.ps1` compiles the C sources for
`arm-linux-musleabihf`, statically links, packs SquashFS using gzip, extracts
the OPK back, and checks the ELF machine id and launcher metadata.

## Linux host

Install Zig, Python 3 and `squashfs-tools`, then run `./build-release.sh`.
The FunKey SDK is the preferred alternative once its exact compatibility with
the selected RG Nano firmware has been confirmed. The current shell script
uses Zig too, to match the Windows bootstrap build.

## Result

The package should be `dist/minenano.opk`; `dist/SHA256SUMS.txt` contains its
SHA-256 digest. The OPK is a SquashFS archive with gzip compression and uses a
`.desktop` filename ending in `.funkey-s.desktop`.

`build/armv7/minenano` is an ELF executable. A successful build and a
successful SquashFS extraction are not evidence that a device can launch it.
