# RG Nano porting notes

The FunKey SDK guide uses an ARM cross-compiler, SDL 1.2 and an OPK launcher
entry named `*.funkey-s.desktop`. The initial port avoids SDL and instead
queries Linux framebuffer geometry and color bitfields directly. This removes
the SDL runtime dependency, but can expose firmware-specific framebuffer and
input differences.

The app expects a writable `/dev/fb0` and readable evdev event files. Confirm
these paths, pixel channel ordering, visible screen size, launcher working
directory, key events, and the libc/kernel ABI on the exact device OS. The
current static musl binary has not yet been run on the RG Nano.

For installation, the FunKey guide places an OPK in any top-level SD-card
folder and notes that custom apps are launched by GMenu2X on the documented
FunKey OS release. RG Nano launcher behavior must be checked separately.
