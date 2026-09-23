#ifndef MINENANO_VOXEL_RENDERER_H
#define MINENANO_VOXEL_RENDERER_H

#include "fbdev.h"
#include "game.h"

int voxel_renderer_load_atlas(const char *path);
void voxel_renderer_draw(Fbdev *fb, const Game *game);

#endif
