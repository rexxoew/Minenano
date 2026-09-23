# Memory plan

There is no device measurement yet. For a 240x240 display, the app allocates a
32-bit RGB framebuffer back-buffer of 230,400 bytes and maps the device's
framebuffer memory. The software renderer has a static 160x160x4-byte image
(102,400 bytes), and the loaded RGB atlas uses 6,144 bytes. The bounded world
uses 65,536 bytes for block ids plus a small player/inventory structure (about
64 KiB total). These buffers account for roughly 395 KiB before libc, stack, allocator metadata,
input state and mapped device memory. Loading a save temporarily allocates
another 65,536-byte world buffer. The ray caster has no audio data.

For the game, measure available process memory on the chosen RG Nano OS first.
Store block ids compactly, keep chunk meshes sparse, cap the texture atlas and
stream chunks inside a fixed budget. Do not convert this preliminary estimate
into an asserted device RAM limit. These are source-level sizes, not a peak-RSS
measurement on the target OS.
