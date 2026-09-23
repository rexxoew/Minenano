# Performance

No device performance has been measured. The playable slice casts a ray for
each framebuffer pixel and copies the CPU-rendered image to the framebuffer.
It has no FPS counter yet, so this cannot be reported as a game benchmark.

Once world rendering exists, benchmark at 240x240, 200x200, 180x180 and
160x160 internal resolutions, with render radii of 2, 3 and 4 chunks. Record
renderer, dimensions, chunk radius, median FPS, worst 1% frame time and peak
resident memory for each run on-device.
