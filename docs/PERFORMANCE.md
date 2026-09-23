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

## Host benchmark (not RG Nano)

Measured 2026-09-23 on Windows with an AMD Ryzen 5 4600G with Radeon Graphics.
Each build renders a fixed 240x240 output with the same generated world and
loaded atlas; five frames warm up the renderer, then 40 frames are timed. The
reported FPS is derived from mean frame time. It describes this desktop only
and must not be compared to the handheld target.

| Internal resolution | Mean ms | Median ms | P95 ms | Mean FPS |
|---|---:|---:|---:|---:|
| 240x240 | 4.365 | 4.130 | 5.307 | 229.1 |
| 200x200 | 2.889 | 2.736 | 3.672 | 346.2 |
| 180x180 | 2.292 | 2.196 | 2.783 | 436.3 |
| 160x160 | 1.857 | 1.774 | 2.214 | 538.6 |
