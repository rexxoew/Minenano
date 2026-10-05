# Memory plan

There is still no device measurement. These are source-level sizes, not a peak-RSS
figure from the target OS.

| Component | Bytes | Notes |
|---|---:|---|
| Chunk cache — block ids + metadata | 1,638,400 | 25 columns x 8 sections x 4096 cells x 2 bytes (id + meta). This replaces the old 786,432-byte full-map array |
| Chunk cache — derived biome masks | 6,400 | 25 columns x 256 `uint8_t` (a pure function of seed/version/coords; never persisted) |
| World streaming scratch | 8,192 | two 4096-byte section buffers for read/write/generate |
| Region store (one open region) | ~20,000 | one file handle plus the decoded 256-entry two-slot index (16,384 bytes raw) |
| Framebuffer back buffer | 230,400 | 240 x 240 x 4, allocated once by `fbdev_open` |
| Renderer staging buffer | 230,400 | static maximum buffer; its pages are touched only when internal resolution differs from the display |
| Texture atlas | 131,072 | 128 x 256 RGBA (PAM P7), loaded from the OPK; 128 tile cells (rows 0–15). The file on disk is 131,141 bytes (69-byte P7 header + 131,072 payload) |
| Cloud field cache | 4,096 | deterministic 64 x 64 tile, rebuilt when world seed changes |
| LOD1 cache | 805,984 at full residency (740,448 typical) | 49 slots (7x7) x 16,384 cells x 1 byte = 802,816, plus 4 occupancy bytes per chunk (196, the 16^3-cell section flags the distant skip reads) and the `Lod`/`LodChunk` descriptors. The E.1 prune never generates or holds the 2x2 slots fully inside the resident window, so a synced window reports 45 resident (4 x 16,384 = 65,536 bytes released). Covers 224x224 blocks of 2x2x2 cells; cells are derived straight from the seed (`lod1_derive_cell`), so the horizon grows **without** adding detailed columns — the 25-column window is untouched |
| `Game` struct + settings | ~4,000 | player transform, inventories, 64 item-entity drops, 16 sparse furnaces, 16 break particles, menu state |
| Scale lookup tables | ~1,000 | allocated for the actual framebuffer width/height |
| **Total reserved/allocated** | **~3.08 MB** | includes the staging buffer; excludes libc, stack and allocator metadata |
This is a source-level budget, not process RSS/PSS or a measure of free memory on
any RG Nano firmware. The framebuffer mapping is `fixed.smem_len` bytes and is a
shared device mapping, so it is listed separately from private heap/static memory.

Notes:

- The **5x5 window is the whole world working set**. The 864x864x128 map is never
  allocated: only the 25 resident columns exist in RAM, and the rest lives in
  region files on the microSD. A full-map allocation would have been about
  182 MiB for the two arrays alone, which is why streaming is a requirement, not
  an optimization.
- The 7x7 configuration would raise the cache to 49 columns (~3.06 MiB) plus
  masks and scratch. It exists in the source but stays **disabled** until a
  physical RG Nano benchmark authorises it; nothing expands the cache from
  desktop FPS.
- At native 240x240 the staging buffer's storage still exists in static memory,
  but the renderer writes directly to the framebuffer back buffer and does not
  touch those pages. The source-level active set is about 2.85 MB (2.04 MB plus
  the 805,200-byte LOD1 cache) before startup scratch, stack, libc and allocator
  overhead.
- Streaming no longer stages a second full world copy: a column is written
  section by section from the resident cache, so the old ~786 KB load-time
  duplication is gone.
- Input state uses about 7.5 KiB of stack for per-device key bitmaps, merged
  key state and edge tracking (eight evdev sources maximum).
- Do not assume a larger cache will fit from the 64 MB physical capacity alone.
  Measure available process memory, generation peak and save behavior on the
  chosen firmware first.
