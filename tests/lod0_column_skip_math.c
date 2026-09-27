/* FASE column skip — F3: can the jump be CLOSED-FORM and BIT-EXACT?
 *
 * This is the gate the phase stops on. The adopted section skip jumps with
 * origin-based division and rebuilds tx/ty/tz by division, and it is
 * byte-identical — but only because it fires on a section that is ENTIRELY
 * air, so a 1-ulp difference in `travelled` has nothing to land on. The dead
 * division prototype (voxel_renderer.c, "DIVISION PROTOTYPE DISABLED") aimed
 * the same arithmetic at a Y plane INSIDE a non-empty section and flipped a
 * texel at frac 0.4375. The F1 census says 99.9% of the visited air sits
 * ABOVE the column's own top block — i.e. the useful jump target is exactly
 * such a Y plane, not a section face.
 *
 * So the question is measured, not argued: run the renderer's exact init and
 * step arithmetic (copied verbatim from cast_impl) as the reference, and ask
 * whether a closed-form jump to the SAME target cell reproduces the DDA state
 * bit for bit.
 *
 *   reference   = step until the cell's y reaches target_y
 *   closed form = t = (plane - py) * ddy, cell = floor(p + r*t),
 *                 tx/ty/tz rebuilt by the renderer's own rebuild pattern
 *
 * Reported: how many samples diverge, whether the landing CELL diverges (the
 * part that would change the image), and the worst float delta. A closed form
 * that reproduces the cell but not the floats still leaves `travelled`
 * different, and the whole point of the section skip's proven form is that
 * this never happens when the destination is a section face.
 *
 * No renderer change, no world change: pure arithmetic, host only. */

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define MAX_STEPS 160

typedef struct {
    int x, y, z;
    float tx, ty, tz, travelled;
    int axis, step;
} Dda;

static int ifloor(float v) { return (int)floorf(v); }

/* cast_impl's init, verbatim (voxel_renderer.c ~2071-2089). */
static void dda_init(Dda *s, float px, float py, float pz, float rx, float ry,
                     float rz, float ddx, float ddy, float ddz) {
    s->x = ifloor(px);
    s->y = ifloor(py);
    s->z = ifloor(pz);
    s->tx = rx < 0.0f ? (px - (float)s->x) * ddx : ((float)s->x + 1.0f - px) * ddx;
    s->ty = ry < 0.0f ? (py - (float)s->y) * ddy : ((float)s->y + 1.0f - py) * ddy;
    s->tz = rz < 0.0f ? (pz - (float)s->z) * ddz : ((float)s->z + 1.0f - pz) * ddz;
    s->travelled = 0.0f;
    s->axis = 0;
    s->step = 0;
}

/* cast_impl's single-axis fallback, verbatim (~2994-3021). */
static void dda_step(Dda *s, int sx, int sy, int sz, float ddx, float ddy,
                     float ddz) {
    if (s->tx < s->ty && s->tx < s->tz) {
        s->travelled = s->tx;
        s->x += sx;
        s->tx += ddx;
        s->axis = 0;
        s->step = sx;
    } else if (s->ty < s->tz) {
        s->travelled = s->ty;
        s->y += sy;
        s->ty += ddy;
        s->axis = 1;
        s->step = sy;
    } else {
        s->travelled = s->tz;
        s->z += sz;
        s->tz += ddz;
        s->axis = 2;
        s->step = sz;
    }
}

/* The closed form under test: jump straight to the plane that enters cell
   target_y, then rebuild the state the way the adopted section skip rebuilds
   it (voxel_renderer.c ~2574-2579). */
static void closed_form(Dda *o, float px, float py, float pz, float rx,
                        float ry, float rz, float ddx, float ddy, float ddz,
                        int target_y) {
    const float t_plane = ry > 0.0f ? ((float)target_y - py) * ddy
                                    : (py - (float)(target_y + 1)) * ddy;
    o->y = target_y;
    o->x = ifloor(px + rx * t_plane);
    o->z = ifloor(pz + rz * t_plane);
    o->tx = rx < 0.0f ? (px - (float)o->x) * ddx
                      : ((float)o->x + 1.0f - px) * ddx;
    o->ty = ry < 0.0f ? (py - (float)o->y) * ddy
                      : ((float)o->y + 1.0f - py) * ddy;
    o->tz = rz < 0.0f ? (pz - (float)o->z) * ddz
                      : ((float)o->z + 1.0f - pz) * ddz;
    o->travelled = t_plane;
    o->axis = 1;
    o->step = ry < 0.0f ? -1 : 1;
}

static uint32_t bits(float v) {
    uint32_t u;
    memcpy(&u, &v, sizeof u);
    return u;
}
static uint32_t ulp_diff(float a, float b) {
    const uint32_t ua = bits(a), ub = bits(b);
    return ua > ub ? ua - ub : ub - ua;
}

typedef struct {
    uint64_t samples;
    uint64_t state_diff;  /* any of tx/ty/tz/travelled differs in bits */
    uint64_t cell_diff;   /* x/y/z differ — this is the one that can move a pixel */
    uint32_t worst_ulp;
    float worst_a, worst_b;
    int worst_target;
} Tally;

static Tally tally;

static void compare(const Dda *ref, const Dda *cf, int target_y) {
    ++tally.samples;
    if (ref->x != cf->x || ref->y != cf->y || ref->z != cf->z) {
        ++tally.cell_diff;
        if (tally.cell_diff <= 3)
            fprintf(stderr,
                    "  cell divergence at y=%d: ref (%d,%d,%d) closed (%d,%d,%d)\n",
                    target_y, ref->x, ref->y, ref->z, cf->x, cf->y, cf->z);
    }
    const uint32_t dt = ulp_diff(ref->travelled, cf->travelled);
    const uint32_t dx = ulp_diff(ref->tx, cf->tx);
    const uint32_t dy = ulp_diff(ref->ty, cf->ty);
    const uint32_t dz = ulp_diff(ref->tz, cf->tz);
    const uint32_t worst = dt > dx ? (dt > dy ? (dt > dz ? dt : dz)
                                             : (dy > dz ? dy : dz))
                                   : (dx > dy ? (dx > dz ? dx : dz)
                                              : (dy > dz ? dy : dz));
    if (worst != 0) ++tally.state_diff;
    if (worst > tally.worst_ulp) {
        tally.worst_ulp = worst;
        tally.worst_a = ref->travelled;
        tally.worst_b = cf->travelled;
        tally.worst_target = target_y;
    }
}

int main(void) {
    /* World-scale positions with awkward fractions: the disabled prototype's
       note is precisely that at world-scale coordinates a 1-ulp difference in
       the plane t falls below the float resolution the walk depends on. */
    static const float pos[] = {0.0f,    0.125f,  0.4375f, 0.5f,
                                0.999f,  63.3f,   431.7f,  862.9375f};
    /* Direction triples: descending (the F1 pool), ascending, level and
       grazing. Normalised below. */
    static const float dirs[][3] = {
        {0.3f, -0.9f, 0.2f},   {0.7f, -0.5f, 0.1f},   {0.1f, -0.99f, 0.05f},
        {0.5f, -0.3f, 0.8f},   {0.3f, 0.9f, 0.2f},    {0.6f, 0.4f, 0.5f},
        {0.05f, 0.995f, 0.02f}, {0.7f, 0.0f, 0.7f},   {1.0f, 0.0001f, 0.0f},
        {0.99f, -0.001f, 0.14f}, {0.02f, -0.0002f, 0.99f},
        {0.577f, -0.577f, 0.577f},
    };
    const int npos = (int)(sizeof(pos) / sizeof(pos[0]));
    const int ndir = (int)(sizeof(dirs) / sizeof(dirs[0]));

    printf("F3 closed-form jump vs incremental DDA — %d positions x %d "
           "directions\n\n", npos, ndir);

    for (int a = 0; a < npos; ++a) {
        for (int b = 0; b < npos; ++b) {
            for (int c = 0; c < npos; ++c) {
                for (int d = 0; d < ndir; ++d) {
                    float rx = dirs[d][0], ry = dirs[d][1], rz = dirs[d][2];
                    const float len = sqrtf(rx * rx + ry * ry + rz * rz);
                    rx /= len;
                    ry /= len;
                    rz /= len;
                    const float px = pos[a], py = pos[b], pz = pos[c];
                    const float ddx = fabsf(1.0f / rx);
                    const float ddy = fabsf(1.0f / ry);
                    const float ddz = fabsf(1.0f / rz);
                    const int sx = rx < 0.0f ? -1 : 1;
                    const int sy = ry < 0.0f ? -1 : 1;
                    const int sz = rz < 0.0f ? -1 : 1;

                    Dda ref;
                    dda_init(&ref, px, py, pz, rx, ry, rz, ddx, ddy, ddz);
                    int prev_y = ref.y;
                    for (int k = 0; k < MAX_STEPS; ++k) {
                        dda_step(&ref, sx, sy, sz, ddx, ddy, ddz);
                        if (ref.y == prev_y) continue;
                        prev_y = ref.y;
                        if (ref.y < 0 || ref.y >= 128) break;
                        Dda cf;
                        closed_form(&cf, px, py, pz, rx, ry, rz, ddx, ddy, ddz,
                                    ref.y);
                        compare(&ref, &cf, ref.y);
                    }
                }
            }
        }
    }

    printf("samples            %llu\n",
           (unsigned long long)tally.samples);
    printf("float state differs %llu (%.1f%%)\n",
           (unsigned long long)tally.state_diff,
           tally.samples ? 100.0 * (double)tally.state_diff / (double)tally.samples
                         : 0.0);
    printf("landing CELL differs %llu (%.1f%%)\n",
           (unsigned long long)tally.cell_diff,
           tally.samples ? 100.0 * (double)tally.cell_diff / (double)tally.samples
                         : 0.0);
    printf("worst ulp delta    %u  (travelled %.9g vs %.9g at y=%d)\n",
           tally.worst_ulp, tally.worst_a, tally.worst_b, tally.worst_target);
    printf("\nverdict: %s\n",
           tally.state_diff == 0
               ? "CLOSED FORM IS BIT-EXACT"
               : "NO bit-exact closed form for a Y-plane jump");
    return tally.state_diff == 0 ? 0 : 1;
}
