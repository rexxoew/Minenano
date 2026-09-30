#include "fbdev.h"
#include "game.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The geometry half of the face-lighting gate (task §7).
 *
 * Face lighting is a change to `shade_hit()`, which runs *after* the DDA has
 * decided what a ray hit and *after* `face_uv_box()` has produced its texture
 * coordinate. So geometry, hits and UVs must be bit-identical, and only the
 * colour of the pixels that hit something may move. That is a claim about the
 * whole frame, not about a sample of it, and this program is how it is
 * checked instead of argued:
 *
 *   - `landing map` — per pixel, the block id, the distance and the cell the
 *     ray landed in. This is the hit decision. Identical before and after
 *     means every ray hit the same block in the same cell at the same
 *     distance: geometry and hit detection unchanged.
 *   - `source map` — per pixel, which path produced it (MISS / LOD0 / LOD1 /
 *     HAZE / WATER). Identical before and after means no hit was gained, lost
 *     or moved between the detailed walk, the distant level, the haze and the
 *     water blend.
 *   - per-path pixel hashes — a hash over only the MISS pixels and only the
 *     HAZE pixels. Those two paths are the sky, and a face-lighting change
 *     must not touch them at all: MISS never calls `shade_hit()`, and HAZE
 *     calls it with `id == BLOCK_UNLOADED`, which overwrites `light` after the
 *     orientation factor is applied.
 *
 * Run the same build twice and the hashes must match (determinism), and run
 * two builds that differ only in the lighting change and the `land`/`src`/
 * `sky`/`haze` hashes must still match while `frame` moves on the terrain
 * poses. The program also asserts the invariants that make those hashes
 * meaningful, so it is a real test and not only a dump.
 *
 * Test build only: the landing and source maps are behind MINENANO_TESTING.
 */

#define CHECK(condition) do { \
    if (!(condition)) { \
        (void)fprintf(stderr, "check failed at %s:%d: %s\n", \
                      __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

#define MAX_PIXELS (240 * 240)

static uint8_t blocks[MAX_PIXELS];
static float distances[MAX_PIXELS];
static uint32_t cells[MAX_PIXELS];
static uint8_t sources[MAX_PIXELS];
static uint32_t frame[MAX_PIXELS];

static uint32_t hash_bytes(uint32_t seed, const void *data, size_t length) {
    const unsigned char *p = (const unsigned char *)data;
    uint32_t h = seed;
    for (size_t i = 0; i < length; ++i) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

/* One pose: where the camera is, what time it is, how far it renders and
   whether the distant level is on. The set is chosen to cover the paths the
   gate has to separate: terrain at close range, the horizon, open sky, water
   and the window border.

   `scene`, when set, names a staged scene in tests/preview_scenes.c and lets
   it place the camera — that is how the water pose reaches a real sea, which
   cannot be found by guessing coordinates. The rest of the fields are applied
   on top of whatever the scene set, so the A/B still differs in nothing but
   the build. */
typedef struct {
    const char *name;
    float yaw;
    float pitch;
    float day_phase;
    uint8_t render_dist;
    int lod;
    const char *scene;
} Pose;

static const Pose poses[] = {
    {"terrain",   0.00f, -0.18f, 0.35f, RENDER_DIST_NORMAL,  1, NULL},
    {"terrain-far", 0.00f, -0.10f, 0.35f, RENDER_DIST_FAR,   1, NULL},
    {"horizon",   0.70f, -0.02f, 0.35f, RENDER_DIST_FAR,     1, NULL},
    {"horizon-nolod", 0.70f, -0.02f, 0.35f, RENDER_DIST_FAR, 0, NULL},
    {"up",        0.00f,  0.55f, 0.35f, RENDER_DIST_NORMAL,  1, NULL},
    {"up-night",  0.00f,  0.55f, 0.90f, RENDER_DIST_NORMAL,  1, NULL},
    {"down",      0.00f, -0.75f, 0.35f, RENDER_DIST_NORMAL,  1, NULL},
    {"dusk",      1.90f, -0.20f, 0.74f, RENDER_DIST_FAR,     1, NULL},
    {"noon",      1.90f, -0.20f, 0.50f, RENDER_DIST_FAR,     1, NULL},
    {"midnight",  1.90f, -0.20f, 0.02f, RENDER_DIST_FAR,     1, NULL},
    {"wide",      3.10f, -0.30f, 0.35f, RENDER_DIST_FAR,     1, NULL},
    {"short",     3.10f, -0.30f, 0.35f, RENDER_DIST_SHORT,   1, NULL},
    /* The three paths that must not regress are the sky (MISS), the haze and
       the water. Water needs a real sea, so it comes from the staged scene.
       The grass material reference runs last: it writes a platform of
       resident edits, and every pose after it would render those edits. */
    {"water",     0.00f, -0.15f, 0.35f, RENDER_DIST_FAR,     1, "water"},
    {"grass",     0.00f, -0.18f, 0.35f, RENDER_DIST_NORMAL,  1, "grass"},
};
#define POSE_COUNT ((int)(sizeof(poses) / sizeof(poses[0])))

static int draw_pose(Game *game, Fbdev *fb, const Pose *pose, int w, int h,
                     uint32_t *frame_hash, uint32_t *land_hash,
                     uint32_t *src_hash, uint32_t *sky_hash,
                     uint32_t *haze_hash, size_t *counts) {
    const size_t count = (size_t)w * (size_t)h;
    if (pose->scene) {
        /* The staged scene owns the camera and the caches for this pose. */
        if (preview_setup_scene(game, pose->scene) < 0) return 1;
    } else {
        game->yaw = pose->yaw;
        game->pitch = pose->pitch;
    }
    game->day_phase = pose->day_phase;
    game->settings.render_dist = pose->render_dist;
    voxel_renderer_set_lod_enabled(pose->lod);
    voxel_renderer_draw(fb, game);

    voxel_renderer_get_landing_map(blocks, distances, cells, count);
    voxel_renderer_get_source_map(sources, count);
    memcpy(frame, fb->pixels, count * sizeof(uint32_t));

    memset(counts, 0, sizeof(size_t) * 8);
    /* Hashes that must not move when only the lighting changes. A pixel that
       hit nothing (MISS) is the sky; a pixel from the haze path is
       BLOCK_UNLOADED, whose `light` is overwritten after the orientation
       factor is applied, so it is the sky too. */
    uint32_t sky = 2166136261u, haze = 2166136261u;
    for (size_t i = 0; i < count; ++i) {
        ++counts[sources[i] < 8 ? sources[i] : 0];
        if (sources[i] == LOD_SOURCE_MISS)
            sky = hash_bytes(sky, &frame[i], sizeof(uint32_t));
        if (sources[i] == LOD_SOURCE_HAZE)
            haze = hash_bytes(haze, &frame[i], sizeof(uint32_t));
    }
    *frame_hash = hash_bytes(2166136261u, frame, count * sizeof(uint32_t));
    *land_hash = hash_bytes(hash_bytes(2166136261u, blocks, count),
                            distances, count * sizeof(float));
    *land_hash = hash_bytes(*land_hash, cells, count * sizeof(uint32_t));
    *src_hash = hash_bytes(2166136261u, sources, count);
    *sky_hash = sky;
    *haze_hash = haze;

    /* Invariants, so a matching hash pair means something.
       The landing map's contract (see the write site in voxel_renderer.c): a
       pixel the cast resolved carries a block id and a positive distance, and
       a pixel that hit nothing carries BLOCK_AIR and a distance of exactly
       -1.0f. A haze pixel IS a resolved hit — it stopped on BLOCK_UNLOADED —
       so it has a landing entry like any other. A source code that disagreed
       with that would mean the hashes below compare two different questions. */
    for (size_t i = 0; i < count; ++i) {
        const uint8_t source = sources[i];
        const int hit = source != LOD_SOURCE_MISS;
        if (hit) {
            if (blocks[i] == BLOCK_AIR || !(distances[i] > 0.0f)) {
                (void)fprintf(stderr,
                              "pose %s: pixel %zu has source %u but block %u "
                              "distance %.4f\n",
                              pose->name, i, (unsigned)source,
                              (unsigned)blocks[i], (double)distances[i]);
                return 1;
            }
        } else if (blocks[i] != BLOCK_AIR || distances[i] != -1.0f) {
            (void)fprintf(stderr,
                          "pose %s: pixel %zu hit nothing but carries a landing "
                          "entry (block %u distance %.4f)\n",
                          pose->name, i, (unsigned)blocks[i],
                          (double)distances[i]);
            return 1;
        }
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        (void)fprintf(stderr, "usage: %s <atlas.ppm> [size]\n", argv[0]);
        return 2;
    }
    if (!voxel_renderer_load_atlas(argv[1])) return 3;
    int size = 240;
    if (argc > 2) {
        const int requested = atoi(argv[2]);
        if (requested >= 96 && requested <= 240) size = requested;
    }
    voxel_renderer_set_size(size, size);

    Fbdev fb;
    memset(&fb, 0, sizeof(fb));
    fb.width = size;
    fb.height = size;
    fb.pixels = (uint32_t *)calloc((size_t)size * (size_t)size,
                                   sizeof(uint32_t));
    if (!fb.pixels) return 4;

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, 0x51ed2701u)) { free(fb.pixels); return 5; }
    /* Shipping defaults, as `game_load_settings` sets them. Functional lighting
       changes no hit and no sky or haze pixel, but it is what the device shows,
       and a gate that ran with it off would not be exercising the shading path
       the player gets. */
    game.settings.lighting = 1;
    game.settings.render_dist = RENDER_DIST_NORMAL;
    game_apply_lighting(&game);
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_load_progress(&game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (game.lod)
        for (int i = 0; i < 10000; ++i)
            if (!lod_stream_step(game.lod)) break;

    voxel_renderer_set_landing_map(1);
    voxel_renderer_set_source_map(1);
    /* The HUD is off: this gate is about world shading, and the cosmetic
       overlays sit on top of world pixels — a HAZE pixel under the hotbar is a
       HAZE pixel whose final colour belongs to the hotbar. Leaving them on
       would mix a UI change into a measurement of the renderer. */
    voxel_renderer_set_hud_enabled(0);

    (void)printf("# shade gate: %d poses at %dx%d, seed 0x51ed2701\n",
                 POSE_COUNT, size, size);
    (void)printf("# columns: pose cam(x,y,z) frame land src sky haze "
                 "miss lod0 lod1 haze_px water\n");

    /* One line per pose. `land` and `src` are the geometry claim: two builds
       that differ only in the lighting must print the same `land` and `src`
       for every pose, the same `sky` and `haze`, and a different `frame` on
       the poses that show terrain. The camera is printed because a staged
       scene places itself, and a pose whose camera moved would make the
       comparison meaningless rather than wrong. */
    for (int i = 0; i < POSE_COUNT; ++i) {
        uint32_t fh = 0, lh = 0, sh = 0, skyh = 0, hazeh = 0;
        size_t counts[8];
        if (draw_pose(&game, &fb, &poses[i], size, size, &fh, &lh, &sh, &skyh,
                      &hazeh, counts))
            return 6;
        (void)printf("%-14s %6.1f,%5.1f,%6.1f %08x %08x %08x %08x %08x "
                     "%7zu %6zu %6zu %8zu %6zu\n",
                     poses[i].name, (double)game.x, (double)game.y,
                     (double)game.z, fh, lh, sh, skyh, hazeh,
                     counts[LOD_SOURCE_MISS], counts[LOD_SOURCE_LOD0],
                     counts[LOD_SOURCE_LOD1], counts[LOD_SOURCE_HAZE],
                     counts[LOD_SOURCE_WATER]);
    }

    /* Determinism, which is what makes the comparison above meaningful: the
       same pose drawn twice in the same process must produce the same frame,
       the same landing map and the same provenance. A renderer whose output
       depended on hidden state would fail here. */
    for (int i = 0; i < POSE_COUNT; ++i) {
        uint32_t f1 = 0, l1 = 0, s1 = 0, k1 = 0, z1 = 0;
        uint32_t f2 = 0, l2 = 0, s2 = 0, k2 = 0, z2 = 0;
        size_t counts[8];
        if (draw_pose(&game, &fb, &poses[i], size, size, &f1, &l1, &s1, &k1,
                      &z1, counts))
            return 6;
        if (draw_pose(&game, &fb, &poses[i], size, size, &f2, &l2, &s2, &k2,
                      &z2, counts))
            return 6;
        CHECK(f1 == f2);
        CHECK(l1 == l2);
        CHECK(s1 == s2);
        CHECK(k1 == k2);
        CHECK(z1 == z2);
    }

    /* BETA173 lighting pass 1. The claim the two-build run used to make is
       asserted here instead, in one process, so it cannot rot: the pass-1
       per-orientation factors and the pre-pass ones must produce the same
       landing map, the same source map, the same sky pixels and the same haze
       pixels, and may differ only in the colour of the terrain they shade.
       A mismatch on `land` or `src` means the factors moved a hit, which they
       cannot: they are read after the DDA has already decided everything.
       `sky` and `haze` are the sky by construction and must not move either —
       the top-face factor is 1.00 in both sets, so even the one orientation
       the change leaves alone is checked against itself. */
    int lighting_frame_moved = 0;
    for (int i = 0; i < POSE_COUNT; ++i) {
        uint32_t f1 = 0, l1 = 0, s1 = 0, k1 = 0, z1 = 0;
        uint32_t f2 = 0, l2 = 0, s2 = 0, k2 = 0, z2 = 0;
        size_t counts[8];
        voxel_renderer_set_face_shade_pass1(1);
        if (draw_pose(&game, &fb, &poses[i], size, size, &f1, &l1, &s1, &k1,
                      &z1, counts))
            return 6;
        voxel_renderer_set_face_shade_pass1(0);
        if (draw_pose(&game, &fb, &poses[i], size, size, &f2, &l2, &s2, &k2,
                      &z2, counts))
            return 6;
        voxel_renderer_set_face_shade_pass1(1);
        if (l1 != l2 || s1 != s2 || k1 != k2 || z1 != z2) {
            (void)fprintf(stderr,
                          "lighting pass1 moved something it must not on pose "
                          "%s: land %s src %s sky %s haze %s\n",
                          poses[i].name, l1 == l2 ? "ok" : "MOVED",
                          s1 == s2 ? "ok" : "MOVED", k1 == k2 ? "ok" : "MOVED",
                          z1 == z2 ? "ok" : "MOVED");
            return 7;
        }
        if (f1 != f2) ++lighting_frame_moved;
    }
    (void)printf("lighting pass1: land/src/sky/haze identical on all %d poses; "
                 "frame moved on %d of them\n",
                 POSE_COUNT, lighting_frame_moved);
    CHECK(lighting_frame_moved > 0);

    /* BETA173 fog pass. Same structure, different expectation, and the
       difference is the point:
         - `land` and `src` must be identical. The fog law is applied after the
           DDA has decided what a ray hit and where, so it cannot move a hit.
         - `sky` must be identical. A MISS pixel is the sky, sampled from the
           ray direction; the fog law is not in that path.
         - `haze` is EXPECTED to move, and it is the only one. A haze pixel is
           BLOCK_UNLOADED shaded with the fog colour at its own distance, so
           the fog law is precisely what it computes — a fog change that left
           `haze` untouched would not have changed anything at all. */
    int fog_frame_moved = 0, fog_haze_moved = 0;
    for (int i = 0; i < POSE_COUNT; ++i) {
        uint32_t f1 = 0, l1 = 0, s1 = 0, k1 = 0, z1 = 0;
        uint32_t f2 = 0, l2 = 0, s2 = 0, k2 = 0, z2 = 0;
        size_t counts[8];
        voxel_renderer_set_fog_legacy(0);
        if (draw_pose(&game, &fb, &poses[i], size, size, &f1, &l1, &s1, &k1,
                      &z1, counts))
            return 6;
        voxel_renderer_set_fog_legacy(1);
        if (draw_pose(&game, &fb, &poses[i], size, size, &f2, &l2, &s2, &k2,
                      &z2, counts))
            return 6;
        voxel_renderer_set_fog_legacy(0);
        if (l1 != l2 || s1 != s2 || k1 != k2) {
            (void)fprintf(stderr,
                          "fog law moved something it must not on pose %s: "
                          "land %s src %s sky %s\n",
                          poses[i].name, l1 == l2 ? "ok" : "MOVED",
                          s1 == s2 ? "ok" : "MOVED", k1 == k2 ? "ok" : "MOVED");
            return 8;
        }
        if (f1 != f2) ++fog_frame_moved;
        if (z1 != z2) ++fog_haze_moved;
    }
    (void)printf("fog pass: land/src/sky identical on all %d poses; frame "
                 "moved on %d, haze moved on %d (expected)\n",
                 POSE_COUNT, fog_frame_moved, fog_haze_moved);
    CHECK(fog_frame_moved > 0);
    CHECK(fog_haze_moved > 0);

    voxel_renderer_set_landing_map(0);
    voxel_renderer_set_source_map(0);
    game_free(&game);
    free(fb.pixels);
    (void)printf("shade gate: determinism and provenance invariants hold\n");
    return 0;
}
