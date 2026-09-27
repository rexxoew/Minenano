/* Worldgen height profile — a diagnostic, not a test.
 *
 * Prints the generator's surface height along a line, so a silhouette seen in
 * a capture can be checked against the real terrain instead of being blamed on
 * the renderer. This is what settled the "rectangular barrier at the horizon"
 * report: the shape is a real plateau, not a cache, LOD or fog edge. See
 * docs/LOD1_DEBUG.md.
 *
 * Build and run (host, no RG Nano number implied):
 *
 *   zig cc -target x86_64-windows-gnu -O2 -I src/game \
 *       scripts/height_profile.c src/game/worldgen.c -lm -o build/height_profile.exe
 *   ./build/height_profile.exe
 *
 * The default camera rule matches the relief scene in tests/lod_benchmark.c:
 * the highest column in a 64x64 box around the world centre, profiled along
 * +z. Change `step`/`count` below to look elsewhere. */

#include "worldgen.h"

#include <stdio.h>

#define SEED 0x51ed2701u
#define VERSION MINENANO_WORLDGEN_VERSION

int main(void) {
    const int cx = WORLD_WIDTH / 2, cz = WORLD_DEPTH / 2;
    const int search = 32;      /* half-extent of the highest-column search */
    const int step = 4;         /* sample spacing along the profile */
    const int count = 200;      /* how far to profile, in blocks */

    int hi = -1, hx = cx, hz = cz;
    for (int z = cz - search; z <= cz + search; z += 2)
        for (int x = cx - search; x <= cx + search; x += 2) {
            const int h = worldgen_surface_height(SEED, VERSION, x, z);
            if (h > hi) { hi = h; hx = x; hz = z; }
        }
    if (hi < 0) {
        puts("no terrain found in the search box");
        return 1;
    }

    printf("highest column (%d,%d) height %d\n", hx, hz, hi);
    printf("profile along +z from that column (x=%d):\n", hx);
    for (int d = 0; d <= count; d += step) {
        const int h = worldgen_surface_height(SEED, VERSION, hx, hz + d);
        printf("  z+%3d  h=%3d  %s\n", d, h,
               h >= hi - 2 ? "** plateau level **" : "");
    }
    return 0;
}
