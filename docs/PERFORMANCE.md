# Performance

No device performance has been measured. The slice casts rays at 160x160,
scales the result to the framebuffer (240x240 on the target), and copies the
CPU-rendered image to the display. Each pixel may traverse up to 40 grid cells,
so the source-level worst case is about 1.02 million voxel-step checks per
frame, before shading and framebuffer conversion. This is a static estimate,
not a timing result. There is no FPS counter, chunk system or adjustable render
distance yet; the visible world is a fixed 64x16x64 volume.

Other internal resolutions have not been benchmarked. Once on-device profiling
is available, compare 240x240, 200x200, 180x180 and 160x160, recording median
FPS, worst 1% frame time and peak resident memory for each run. Do not claim
any FPS target has been met before those measurements exist.
