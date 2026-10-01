# Hardware target notes

The project targets the Anbernic RG Nano, which [Anbernic lists](https://win.anbernic.com/cn/chanpin/340.html)
with a 240x240 display, 1.2 GHz Cortex-A7 CPU, 64 MB DDR2 and Linux. The
[FunKey-S OS source](https://github.com/FunKey-Project/FunKey-OS) identifies
the Allwinner V3s Cortex-A7 family; the
[NeoBox RG Nano OS source](https://github.com/bigfatbrowncat/NeoBox-RG_Nano-OS)
is a FunKey-OS fork. This makes the
[FunKey SDK](https://doc.funkey-project.com/developer_guide/tutorials/build_system/build_program_using_sdk/)
a credible starting point, but does not establish binary compatibility with
every stock or custom RG Nano firmware. Available RAM for an app will be lower
than the listed physical-memory capacity and still needs a device measurement.

The app currently queries `/dev/fb0` at startup and uses its reported pixel
format, pitch, offsets and geometry. Input is read from available Linux
`/dev/input/event*` devices. Neither node permissions nor event mapping have
been confirmed on a physical RG Nano. Do not treat the splash scene as a
hardware validation result.

The stock RG Nano OS, FunKey OS, DrUm78 builds and other custom firmware may
ship different kernels, launchers and runtime libraries. This bootstrap avoids
SDL and dynamically linked libraries, but still needs runtime validation on
each target image.

## CPU clock

The game does not change CPU frequency, governor, or power policy. The system
firmware remains responsible for clock management; all performance observations
must be measured on the device and are not inferred from the processor's rated
maximum.