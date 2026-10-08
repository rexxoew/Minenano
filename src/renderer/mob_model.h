#ifndef MINENANO_MOB_MODEL_H
#define MINENANO_MOB_MODEL_H

#include <stdint.h>

#include "mobs.h"

/* Low-poly articulated cuboid models for the three mob kinds, in the spirit
   of the classic boxy voxel look (original proportions and palette, no
   copied assets).

   Deliberately NOT a general 3D pipeline: no global depth buffer, no
   textures, no GPU, no mesh system. Each mob is a tiny hierarchy of boxes
   (Mob -> Body -> Head/Limbs) that is transformed with one yaw rotation plus
   small limb swings, projected with the same camera basis the world raycaster
   uses, backface-culled, painter-sorted *within the mob*, and flat-shaded by
   face orientation. Mob-vs-world occlusion stays the caller's job (the
   existing feet/head visibility rays in draw_mobs): this module only decides
   which pixels the mob itself owns. */
typedef struct {
    float fw_x, fw_y, fw_z; /* camera forward (unit) */
    float rt_x, rt_z;       /* camera right, already includes the 0.68 factor */
    float up_x, up_y, up_z; /* camera up, already includes the 0.68 factor */
    float half_w, half_h;   /* half the framebuffer size in pixels */
} MobCam;

/* Draws one live mob into the 32-bit framebuffer. No-op for NULL kinds,
   dead mobs, mobs behind the camera or past `max_depth`. Faces that fall
   outside the frame are clipped, never wrapped. */
void mob_model_draw(uint32_t *target, int w, int h, const MobCam *cam,
                    float cam_x, float cam_y, float cam_z, const Mob *mob,
                    float max_depth);

/* Rest-pose world-axis-aligned bounds of the model's boxes, in mob-local
   blocks (x right, y up from the feet, z forward). Limb swing overshoots
   these by under 0.10 blocks; the consistency test allows 0.15. */
void mob_model_bounds(uint8_t kind, float *min_x, float *min_y,
                      float *min_z, float *max_x, float *max_y,
                      float *max_z);

/* Lifetime counters for the cost report: boxes transformed, faces rasterized
   and pixels written since the last reset. A few integer increments per mob;
   negligible next to one raycaster scanline. */
void mob_model_stats_reset(void);
void mob_model_stats_get(int *boxes, int *faces, int *pixels);

/* Nanosecond accumulators per stage (model transform / face setup+project /
   rasterize). Off by default: enabling is one branch per mob and three clock
   reads per drawn mob, so the measured code is the shipped code. Harnesses
   enable it; the game never does. */
void mob_model_profile_enable(int enabled);
void mob_model_profile_reset(void);
void mob_model_profile_get(unsigned long long *transform_ns,
                           unsigned long long *project_ns,
                           unsigned long long *raster_ns,
                           unsigned long long *mob_count);

#endif
