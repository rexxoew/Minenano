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

#endif
