#ifndef MINENANO_PREVIEW_SCENES_H
#define MINENANO_PREVIEW_SCENES_H

#include "game.h"

/* Camera scenes shared by tests/render_preview.c (the PNG captures) and
 * tests/lod_post_fog_ab.c (the A/B analysis), so a capture and the numbers
 * printed next to it always describe the same pose.
 *
 * Returns 1 when `name` is a camera scene and the camera was placed, 0 when
 * the name is unknown (an overlay name or "none"): the caller then keeps the
 * default spawn camera, exactly as render_preview did before these scenes
 * existed. Scenes that stand outside the spawn window (water, border)
 * re-centre both caches on the camera and stream them to completion. */
int preview_setup_scene(Game *game, const char *name);

#endif
