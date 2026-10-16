#ifndef MINENANO_WORLD_SIM_H
#define MINENANO_WORLD_SIM_H

#include "game.h"

/* One deferred batch of the world's own slow rules — grass creep, fluid
   spread, fire, the redstone sweep — run on the same 3-frame cadence the rest
   of the deferred work keeps (furnaces, crops, autosave). Bounded per batch:
   a few hashed columns near the player, plus the redstone box, so the call
   cannot eat a frame on the panel.
 *
 * Split out of game.c: the caller still owns when a batch runs, this module
 * owns what a batch means. */
void world_sim_tick(Game *game);

/* Grows the sapling at (x,y,z) into an era oak (trunk 4-6, `roll` picks the
   height and the trimmed corners). Returns 1 when the tree stood up; 0 and
   no change when the soil is wrong or the trunk/crown space is obstructed. */
int world_sim_grow_tree(Game *game, int x, int y, int z, uint32_t roll);

/* Bonemeal on the cell: a sapling tries to grow, a crop ripens, a grass top
   sprouts tall grass and flowers around it. Returns 1 when the dose is spent
   (the caller removes it from the hand), 0 when the cell takes no bonemeal. */
int world_sim_fertilize(Game *game, int x, int y, int z, uint32_t roll);

/* One storm lightning strike onto the top of a column hashed from `h` near
   the player: a flammable top catches on Normal/Hard. Returns 1 with the
   struck surface cell, 0 when the column had no surface (or is unloaded). */
int world_sim_lightning(Game *game, uint32_t h, int *out_x, int *out_y,
                        int *out_z);

/* Tells the fire pass a flame now stands at (x,y,z) (flint, lightning, lava),
   so it is ticked without waiting for the discovery scan. Advisory. */
void world_sim_note_fire(int x, int y, int z);

#endif
