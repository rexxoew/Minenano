#include "fbdev.h"
#include "game.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"
#include "worldgen.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Exact pool total for one kind+id, so staged captures show the intended
   counts on top of a fresh world's dirt/planks. */
static void stock(Game *game, uint8_t kind, uint8_t id, unsigned amount) {
    (void)game_inv_remove(game, kind, id, 1000000u);
    (void)game_inv_add(game, kind, id, amount);
}

/* Put the craft browser's cursor on a recipe the way UP/DOWN and the category
   tabs would (the same walk tests/test_inventory_flow.c uses). Setting
   `crafting_selection` alone leaves the category/group/variant header above
   the recipe showing whatever it held before, so a staged capture could show
   "PICK" over a diamond block; going through the cursor keeps the header and
   the recipe describing the same row. */
static int focus_recipe(Game *game, int recipe_id) {
    for (int c = 0; c < game_craft_category_count(); ++c)
        for (int g = 0; g < game_craft_category_group_count(c); ++g)
            for (int v = 0; v < game_craft_group_variant_count(c, g); ++v)
                if (game_craft_group_recipe(c, g, v) == recipe_id) {
                    game->craft_category = (uint8_t)c;
                    game->craft_group = (uint8_t)g;
                    game->craft_variant = (uint8_t)v;
                    game->crafting_selection = (uint8_t)recipe_id;
                    return 1;
                }
    return 0;
}

int main(int argc, char **argv) {
    /* atlas out.ppm [yaw] [pitch] [day_phase] [overlay] [render_dist] [lod]
       [fog] [steps] [skip] [height] [size] [lod_dist] [post_fog_cap]
       fog  <= 0 leaves the preset fog alone; a large value (e.g. 1000) turns
            the haze off entirely so a hard edge at the horizon becomes
            visible instead of being masked by the fog colour.
       steps<= 0 leaves the preset ray budget alone.
       skip  -1 follows the preset, 0/1 forces the empty-section skip.
       height> 0 overrides the camera Y (feet-relative eye height is added),
            for the "high camera" diagnostic views.
       size  > 0 sets the internal render resolution; the framebuffer stays
            240x240 so the scaling path is exercised, as on the device.
       lod_dist > 0 overrides the distance past which faces stop being textured
            (the flat-colour cutoff), independently of the fog.
       post_fog_cap 0/1: the LOD1 post-fog cap (default 1 = shipping walk,
            adopted after the 12-scene identity check; 0 = the old full walk).
            Captures A and B differ in this one flag only.
       frame_cache 0/1: the frame camera-column cache (default on). 0 restores
            one world_resolve_column per ray, so an A/B capture pair differs
            in this flag only; the two frames must be byte-identical. Test
            build only.
        water_resume 0/1: the water re-cast continuation (default on). 0 makes
             the re-cast walk from the camera origin as it did before the
             continuation existed, so an A/B capture pair differs in this flag
             only; the two frames must be byte-identical. Test build only.
        entry_vertical 0/1 (argv[18]): conditional section-entry vertical
             occupancy (default FAR preset). 0/1 forces it off/on so an A/B
             pair differs in this flag only; must be byte-identical.
       hud 0/1 (argv[19]): the HUD layer (hotbar, held item, overlays). Absent
             leaves it on, as the device shows it; 0 takes it off so a
             material capture is only the world, which is what the staged
             scenes (grass) measure.
       face_shade 0/1 (argv[20]): the per-orientation lighting factors
             (BETA173 lighting pass 1). Absent or 1 is the shipping set; 0 is
             the pre-pass set. Both captures of a BETA173 A/B come from THIS
             binary with only this flag differing, so no scene can drift
             between the two builds and be mistaken for a lighting change.
             Test build only.
       fog_legacy 0/1 (argv[21]): the fog curve (BETA173 fog pass). Absent or 0
             is the shipping smoothstep-from-a-start-offset law; 1 is the
             pre-pass linear law. Both captures of a fog A/B come from THIS
             binary with only this flag differing. Test build only.
       weather 0/1/2 (argv[22]): Beta weather override for showcase
             captures (0 clear, 1 rain, 2 snow). Absent leaves the shipping
             state machine alone (a fresh game starts clear); present pins
             the weather and freezes its timer, with anim_time fixed so the
             streaks land deterministically. Capture-only.
       Camera scenes (overlay slot): seam, region, worldgen, flat, low, high,
            far, sky, climbing, descending, water, border, grass, beach,
            overlook, forest, cave, village, falls - see
            tests/preview_scenes.c. UI overlays stay in this file. */
    if (argc < 3 || argc > 23) return 2;
    if (!voxel_renderer_load_atlas(argv[2])) return 3;
    const char *visual_catalog = getenv("MINENANO_VISUAL_CATALOG");
    if (visual_catalog && visual_catalog[0] &&
        !voxel_renderer_enable_visual_catalog(visual_catalog)) {
        (void)fprintf(stderr, "invalid MINENANO_VISUAL_CATALOG path\n");
        return 3;
    }
    if (argc > 13) {
        const int pixels = atoi(argv[13]);
        if (pixels > 0) voxel_renderer_set_size(pixels, pixels);
    }
    if (argc > 15) voxel_renderer_set_lod1_post_fog_cap(atoi(argv[15]) != 0);
    /* Frame-column cache for the initial resolve of every ray. Absent leaves
       the shipping default (on); 0 forces the pre-cache path so an A/B pair
       differs in this one flag only. Test build only. */
    if (argc > 16) voxel_renderer_set_frame_column_cache(atoi(argv[16]) != 0);
    /* Water re-cast continuation. Absent leaves the shipping default (on); 0
       restores the walk from the camera origin so an A/B pair differs in this
       one flag only. Test build only. */
    if (argc > 17) voxel_renderer_set_water_resume(atoi(argv[17]) != 0);
    /* Conditional section-entry vertical occupancy (Iteration 33, adopted
       FAR-only). Absent leaves the preset default (FAR on); 0/1 forces it
       off/on so an A/B capture pair differs in this one flag only. With the
       FAR pin below (steps/fog) both captures run the same budget. */
    if (argc > 18) voxel_renderer_set_section_entry_vertical(atoi(argv[18]) != 0);
    if (argc > 19) voxel_renderer_set_hud_enabled(atoi(argv[19]) != 0);
    if (argc > 20) voxel_renderer_set_face_shade_pass1(atoi(argv[20]) != 0);
    if (argc > 21) voxel_renderer_set_fog_legacy(atoi(argv[21]) != 0);
    Fbdev fb = {0};
    int force_weather = -1;
    if (argc > 22) force_weather = atoi(argv[22]);
    fb.width = 240;
    fb.height = 240;
    fb.pixels = (uint32_t *)calloc((size_t)fb.width * fb.height,
                                   sizeof(uint32_t));
    if (!fb.pixels) return 4;
    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, 0x51ed2701u)) { free(fb.pixels); return 7; }
    /* The device path is `game_load_settings`, and it ships functional lighting
       ON. A harness that only calls `game_init` gets `settings.lighting = 0`
       from the struct zeroing, i.e. flat ambient shading with sky occlusion and
       torch light switched off — which is how every gate capture before this
       line was taken, and why a cave photographed as a lit corridor. The
       shipping defaults are set explicitly here rather than by reading a config
       file, so a capture cannot depend on whatever `minenano.cfg` happens to be
       lying around. */
    game.settings.lighting = 1;
    game.settings.render_dist = RENDER_DIST_NORMAL;
    /* Diagnostic: force the setting off, so a capture pair that differs only in
       this can show whether the functional-lighting path reaches the frame at
       all. Absent in normal use. */
    if (getenv("MINENANO_NO_LIGHTING")) game.settings.lighting = 0;
    game_apply_lighting(&game);
    /* Pinned weather for showcase captures (argv[22]). The timer is frozen
       far out so no roll can fire, and anim_time is fixed so the streaks
       land on the same pixels every run. */
    if (force_weather >= 0 && force_weather < WEATHER_COUNT) {
        game.weather = (uint8_t)force_weather;
        game.weather_timer = 3600.0f;
        game.anim_time = 12.0f;
    }
    for (int i = 0; i < 300000; ++i) {
        const WorldStepResult r = game_load_progress(&game);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    /* Fill the distant LOD cache as well, so captures show the horizon and
       not a haze ring where the detailed window ends. */
    if (game.lod)
        for (int i = 0; i < 10000; ++i)
            if (!lod_stream_step(game.lod)) break;

    if (argc > 3) game.yaw = strtof(argv[3], NULL);
    if (argc > 4) game.pitch = strtof(argv[4], NULL);
    if (argc > 5) game.day_phase = strtof(argv[5], NULL);
    /* 0 = short, 1 = normal, 2 = far. Lets a capture compare view distance. */
    if (argc > 7) {
        const int mode = atoi(argv[7]);
        if (mode >= 0 && mode < RENDER_DIST_COUNT)
            game.settings.render_dist = (uint8_t)mode;
    }
    /* 0 = LOD1 off (haze where the detailed window ends), 1 = LOD1 on (the
       same viewpoint with terrain beyond it). Captures the A/B alone: yaw,
       pitch, budget and preset stay identical between the two runs.
       Negative = leave the renderer's default alone. */
    if (argc > 8 && atoi(argv[8]) >= 0)
        voxel_renderer_set_lod_enabled(atoi(argv[8]) != 0);
    /* Diagnostic overrides. Pinning the ray budget is what makes the
       section-skip switch stick: apply_render_dist() rewrites the flag from
       the preset on every frame unless the budget is pinned first. */
    {
        const float fog = argc > 9 ? strtof(argv[9], NULL) : -1.0f;
        const int steps = argc > 10 ? atoi(argv[10]) : -1;
        const int skip = argc > 11 ? atoi(argv[11]) : -1;
        const float lod_dist = argc > 14 ? strtof(argv[14], NULL) : -1.0f;
        if (fog > 0.0f || steps > 0 || lod_dist > 0.0f) {
            const float pin_fog = fog > 0.0f ? fog : 96.0f;
            voxel_renderer_set_ray_budget(
                steps > 0 ? steps : 240, pin_fog,
                lod_dist > 0.0f ? lod_dist : pin_fog * 0.75f);
        }
        if (skip >= 0) voxel_renderer_set_section_skip(skip != 0);
    }
    if (argc > 6 && strcmp(argv[6], "mining") == 0) {
        /* Deterministic mining scene: a flat stone platform, a mid-progress
           target and live debris so capture shows cracks plus particles. */
        const int cx = 432, cz = 432;            for (int z = cz - 4; z <= cz + 12; ++z)
                for (int x = cx - 8; x <= cx + 8; ++x)
                    for (int y = 1; y < 40; ++y)
                        (void)game_set_block(&game, x, y, z, BLOCK_AIR);
        for (int z = cz - 4; z <= cz + 12; ++z)
            for (int x = cx - 8; x <= cx + 8; ++x)
                (void)game_set_block(&game, x, 4, z, BLOCK_STONE);
        game.x = (float)cx + 0.5f;
        game.z = (float)cz + 0.5f;
        game.y = 5.0f + PLAYER_EYE_HEIGHT;
        game.yaw = 0.0f;
        game.pitch = -0.85f;
        game.grounded = 1;
        game.mining_x = cx;
        game.mining_y = 4;
        game.mining_z = cz + 2;
        game.mining_block = BLOCK_STONE;
        game.mining_progress = 0.8f;
        game.target_x = cx;
        game.target_y = 4;
        game.target_z = cz + 2;
        stock(&game, RECIPE_BLOCK, BLOCK_DIRT, 10);
        game.selected_block = BLOCK_DIRT;
        for (int i = 0; i < 6; ++i) {
            game.break_particles[i].alive = 1;
            game.break_particles[i].age = 0.1f * (float)i;
            game.break_particles[i].lifetime = 0.9f;
            game.break_particles[i].block_id = BLOCK_STONE;
            game.break_particles[i].x = (float)cx + 0.5f - 0.8f + 0.3f * (float)i;
            game.break_particles[i].y = 5.6f - 0.25f * (float)i;
            game.break_particles[i].z = (float)cz + 1.4f;
            game.break_particles[i].vx = -0.6f + 0.3f * (float)i;
            game.break_particles[i].vy = 1.2f - 0.3f * (float)i;
            game.break_particles[i].vz = 0.4f;
        }
    } else if (argc > 6 && strcmp(argv[6], "shallows") == 0) {
        /* Shallow-water showcase: a banked 2-deep pool over sand on the
           live terrain, camera outside above the banks looking in so the
           floor shows through the surface. The Beta shallows tint fires
           here and nowhere foggy. */
        const int cx = 432, cz = 432;
        int h = worldgen_surface_height(game.seed, MINENANO_WORLDGEN_VERSION,
                                        cx, cz);
        if (h < 1) h = 1;
        if (h > WORLD_HEIGHT - 8) h = WORLD_HEIGHT - 8;
        for (int z = cz - 7; z <= cz + 7; ++z)
            for (int x = cx - 7; x <= cx + 7; ++x) {
                const int rim = x <= cx - 6 || x >= cx + 6 || z <= cz - 6 ||
                                z >= cz + 6;
                for (int y = h + 1; y <= h + 7; ++y)
                    (void)game_set_block(&game, x, y, z, BLOCK_AIR);
                (void)game_set_block(&game, x, h, z, BLOCK_SAND);
                if (rim) {
                    (void)game_set_block(&game, x, h + 1, z, BLOCK_SAND);
                    (void)game_set_block(&game, x, h + 2, z, BLOCK_SAND);
                } else {
                    (void)game_set_block(&game, x, h + 1, z, BLOCK_WATER);
                    (void)game_set_block(&game, x, h + 2, z, BLOCK_WATER);
                }
            }
        game.x = (float)(cx + 10) + 0.5f;
        game.z = (float)cz + 0.5f;
        game.y = (float)(h + 8) + PLAYER_EYE_HEIGHT;
        game.yaw = -1.5708f;
        game.pitch = -0.5f;
        game.grounded = 1;
    } else if (argc > 6 && strcmp(argv[6], "crafting") == 0) {
        game.crafting_open = 1;
        (void)focus_recipe(&game, CRAFT_RECIPE_WOOD_STAIRS);
        stock(&game, RECIPE_BLOCK, BLOCK_PLANKS, 6);
    } else if (argc > 6 && strcmp(argv[6], "furnace") == 0) {
        const int fx = (int)game.x, fz = (int)game.z;
        (void)game_set_block(&game, fx, (int)game.y, fz + 3, BLOCK_FURNACE);
        game.target_x = (int16_t)fx;
        game.target_y = (int16_t)game.y;
        game.target_z = (int16_t)(fz + 3);
        game.furnace_count = 1;
        memset(&game.furnaces[0], 0, sizeof(FurnaceEntity));
        game.furnaces[0].x = (int16_t)fx;
        game.furnaces[0].y = (int16_t)game.y;
        game.furnaces[0].z = (int16_t)(fz + 3);
        game.furnaces[0].input_id = BLOCK_IRON_ORE;
        game.furnaces[0].input_count = 3;
        game.furnaces[0].fuel_id = ITEM_COAL;
        game.furnaces[0].fuel_count = 2;
        game.furnace_open = 1;
    } else if (argc > 6 && strcmp(argv[6], "inventory") == 0) {
        /* The real-inventory pane: a mixed pool with one marked slot, so the
           capture shows occupied and empty wells, quantities, the mark and
           the hotbar references together. */
        game.inventory_open = 1;
        game.inventory_tab = INVENTORY_TAB_INVENTORY;
        stock(&game, RECIPE_BLOCK, BLOCK_COBBLESTONE, 64);
        stock(&game, RECIPE_BLOCK, BLOCK_PLANKS, 32);
        stock(&game, RECIPE_BLOCK, BLOCK_DIRT, 12);
        stock(&game, RECIPE_BLOCK, BLOCK_TORCH, 8);
        stock(&game, RECIPE_MATERIAL, ITEM_COAL, 21);
        stock(&game, RECIPE_MATERIAL, ITEM_DIAMOND, 3);
        stock(&game, RECIPE_MATERIAL, ITEM_IRON_INGOT, 7);
        stock(&game, RECIPE_MATERIAL, ITEM_STICK, 14);
        /* A worn wood pick in the pool, bound to a shortcut: the capture
           shows a tool cell, the HAND line and the hotbar tool well. */
        stock(&game, RECIPE_TOOL, TOOL_OUTPUT(TOOL_PICKAXE, PICKAXE_WOOD),
              1);
        game.inv_cursor = 1;
        game.inv_source = 0;
        game.hotbar_index = 1;
        for (int i = 0; i < INV_SLOT_LIMIT; ++i) {
            if (game.slots[i].count > 0 &&
                game.slots[i].kind == RECIPE_TOOL) {
                (void)game_hotbar_bind(&game, 4, i);
                break;
            }
        }
    } else if (argc > 6 &&
               (strcmp(argv[6], "items") == 0 ||
                strcmp(argv[6], "catalog") == 0)) {
        /* The read-only catalog (the overlay is still accepted as "items"
           so the older capture scripts keep working). */
        game.inventory_open = 1;
        game.inventory_tab = INVENTORY_TAB_CATALOG;
        stock(&game, RECIPE_MATERIAL, ITEM_COAL, 21);
        stock(&game, RECIPE_MATERIAL, ITEM_DIAMOND, 3);
        stock(&game, RECIPE_MATERIAL, ITEM_REDSTONE_DUST, 8);
        stock(&game, RECIPE_MATERIAL, ITEM_LAPIS_LAZULI, 0);
        stock(&game, RECIPE_MATERIAL, ITEM_IRON_INGOT, 7);
        stock(&game, RECIPE_MATERIAL, ITEM_GOLD_INGOT, 0);
        stock(&game, RECIPE_MATERIAL, ITEM_STICK, 14);
        stock(&game, RECIPE_MATERIAL, ITEM_FLINT, 2);
        game.catalog_index = 0;
    } else if (argc > 6 && strcmp(argv[6], "craft") == 0) {
        /* The craft pane reached from the inventory rather than from a table:
           the point of the tab is that this is the same screen. */
        game.inventory_open = 1;
        game.inventory_tab = INVENTORY_TAB_CRAFT;
        (void)focus_recipe(&game, CRAFT_RECIPE_WOOD_STAIRS);
        stock(&game, RECIPE_BLOCK, BLOCK_PLANKS, 6);
    } else if (argc > 6 && strcmp(argv[6], "craftmissing") == 0) {
        /* The same pane with the ingredients absent: the MISSING chip and the
           red cost lines are the feedback the player acts on. */
        game.inventory_open = 1;
        game.inventory_tab = INVENTORY_TAB_CRAFT;
        (void)focus_recipe(&game, CRAFT_RECIPE_DIAMOND_BLOCK);
        stock(&game, RECIPE_MATERIAL, ITEM_DIAMOND, 2);
    } else if (argc > 6 && strcmp(argv[6], "craft-multi") == 0) {
        /* Half a two-ingredient recipe: a green tick and a red cross on
           adjacent REQUIRED lines — the mixed case, at the depth most of the
           table reaches (see craft-multi3 for the three-line maximum). */
        game.inventory_open = 1;
        game.inventory_tab = INVENTORY_TAB_CRAFT;
        (void)focus_recipe(&game, CRAFT_RECIPE_WOOD_PICK);
        stock(&game, RECIPE_BLOCK, BLOCK_PLANKS, 3);
        stock(&game, RECIPE_MATERIAL, ITEM_STICK, 1);
    } else if (argc > 6 && strcmp(argv[6], "craft-multi3") == 0) {
        /* The tallest REQUIRED block the table can hold: a three-ingredient
           recipe (POWERED RAIL), two lines satisfied and the third not. This
           is the case the `cost_y` stop has to keep clear of [CRAFT]. */
        game.inventory_open = 1;
        game.inventory_tab = INVENTORY_TAB_CRAFT;
        (void)focus_recipe(&game, CRAFT_RECIPE_POWERED_RAIL);
        stock(&game, RECIPE_MATERIAL, ITEM_GOLD_INGOT, 6);
        stock(&game, RECIPE_MATERIAL, ITEM_STICK, 1);
        stock(&game, RECIPE_MATERIAL, ITEM_REDSTONE_DUST, 0);
    } else if (argc > 6 && strcmp(argv[6], "status") == 0) {
        /* HUD with a status toast, to check feedback legibility. */
        game.status_message = STATUS_SAVED;
        game.status_timer = 30.0f;
    } else if (argc > 6 && strcmp(argv[6], "hint") == 0) {
        /* The first-60s hint toast, with the LONGEST of the four strings
           (`SELECT: CRAFT`): if that one fits the 240 px bar with its frame
           intact, the other three do too. This capture is the image half of
           the hint checks in tests/test_feel_pass.c. */
        game.status_message = STATUS_HINT_CRAFT;
        game.status_timer = 30.0f;
    } else if (argc > 6 && strcmp(argv[6], "health") == 0) {
        /* Health HUD, full. Health ONLY: this game has no hunger bar, so the
           row above the hotbar is hearts and nothing else. The three health
           scenes are the same viewpoint and differ only in `health`, so the
           row can be compared across full / partial / low. */
        game.health = MAX_PLAYER_HEALTH;
        stock(&game, RECIPE_BLOCK, BLOCK_DIRT, 10);
        game.selected_block = BLOCK_DIRT;
    } else if (argc > 6 && strcmp(argv[6], "health-hurt") == 0) {
        /* 13 of 20: six full hearts plus a half, which is the case the half
           heart exists for. */
        game.health = 13;
        stock(&game, RECIPE_BLOCK, BLOCK_DIRT, 10);
        game.selected_block = BLOCK_DIRT;
    } else if (argc > 6 && strcmp(argv[6], "health-low") == 0) {
        /* 3 of 20: one full heart plus a half, and the empty outlines have to
           stay readable against the terrain behind them. */
        game.health = 3;
        stock(&game, RECIPE_BLOCK, BLOCK_DIRT, 10);
        game.selected_block = BLOCK_DIRT;
    } else if (argc > 6 && strcmp(argv[6], "furnace-refused") == 0) {
        /* A refusal raised from INSIDE the furnace panel. This is the case that
           used to produce no visible response at all: the toast was drawn only
           by the world HUD, which the panel covers, so the message expired
           unseen. The status takes the panel's own hint line. */
        const int fx = (int)game.x, fz = (int)game.z;
        (void)game_set_block(&game, fx, (int)game.y, fz + 3, BLOCK_FURNACE);
        game.target_x = (int16_t)fx;
        game.target_y = (int16_t)game.y;
        game.target_z = (int16_t)(fz + 3);
        game.furnace_count = 1;
        memset(&game.furnaces[0], 0, sizeof(FurnaceEntity));
        game.furnaces[0].x = (int16_t)fx;
        game.furnaces[0].y = (int16_t)game.y;
        game.furnaces[0].z = (int16_t)(fz + 3);
        game.furnace_open = 1;
        game.status_message = STATUS_NEED_MATERIALS;
        game.status_timer = 30.0f;
    } else if (argc > 6 && strcmp(argv[6], "inventory-refused") == 0) {
        /* The same for the inventory pane: an action refused while the panel
           is open. */
        game.inventory_open = 1;
        game.inventory_tab = INVENTORY_TAB_INVENTORY;
        stock(&game, RECIPE_BLOCK, BLOCK_COBBLESTONE, 64);
        game.status_message = STATUS_NO_BLOCKS_LEFT;
        game.status_timer = 30.0f;
    } else if (argc > 6 && strcmp(argv[6], "craft-refused") == 0) {
        /* And for the craft pane. */
        game.inventory_open = 1;
        game.inventory_tab = INVENTORY_TAB_CRAFT;
        (void)focus_recipe(&game, CRAFT_RECIPE_DIAMOND_BLOCK);
        stock(&game, RECIPE_MATERIAL, ITEM_DIAMOND, 2);
        game.status_message = STATUS_NEED_MATERIALS;
        game.status_timer = 30.0f;
    } else if (argc > 6 && strcmp(argv[6], "pause") == 0) {
        /* The pause menu, the tallest panel in the game: fourteen rows at
           scale 2. Captured so the panel can be checked for fitting inside the
           240 px display with its frame intact. */
        game.paused = 1;
        game.menu_index = MENU_RENDER_SIZE;
        game.settings.render_size = RENDER_240;
    } else if (argc > 6 && strcmp(argv[6], "furnace-sand") == 0) {
        /* The furnace labels for the four ids that used to collide on "GOLD":
           sand and cobblestone in, glass and stone out. This capture is the
           image half of tests/test_furnace_labels.c. */
        const int fx = (int)game.x, fz = (int)game.z;
        (void)game_set_block(&game, fx, (int)game.y, fz + 3, BLOCK_FURNACE);
        game.target_x = (int16_t)fx;
        game.target_y = (int16_t)game.y;
        game.target_z = (int16_t)(fz + 3);
        game.furnace_count = 1;
        memset(&game.furnaces[0], 0, sizeof(FurnaceEntity));
        game.furnaces[0].x = (int16_t)fx;
        game.furnaces[0].y = (int16_t)game.y;
        game.furnaces[0].z = (int16_t)(fz + 3);
        game.furnaces[0].input_id = BLOCK_SAND;
        game.furnaces[0].input_count = 5;
        game.furnaces[0].fuel_id = ITEM_COAL;
        game.furnaces[0].fuel_count = 12;
        game.furnaces[0].output_id = BLOCK_GLASS;
        game.furnaces[0].output_count = 2;
        game.furnaces[0].cook_ticks = 120;
        game.furnace_open = 1;
        game.furnace_selection = 2;
    } else if (argc > 6 && strcmp(argv[6], "modifier") == 0) {
        /* HUD with the L modifier held, so the [L] marker and the chord list
           can be checked against the plain hint at 240x240. */
        game.modifier_held = 1;
    } else if (argc > 6 && strcmp(argv[6], "perf") == 0) {
        /* The performance overlay as it reads on the device panel: FPS, frame
           time, resident memory. Values are illustrative; on hardware the
           sampler fills them from the real frame loop. */
        game.perf_overlay = 1;
        game.perf_fps = 58.0f;
        game.perf_frame_ms = 17.2f;
        game.perf_rss_kib = 2840;
    } else if (argc > 6 && strcmp(argv[6], "mainmenu") == 0) {
        /* Startup title screen with a save available and creative selected. */
        game.main_menu = 1;
        game.main_menu_has_save = 1;
        game.main_menu_index = MAIN_CONTINUE;
        game.game_mode = GAME_MODE_CREATIVE;
    } else if (argc > 6 && (strcmp(argv[6], "worlds") == 0 ||
                            strcmp(argv[6], "world-create") == 0 ||
                            strcmp(argv[6], "world-edit") == 0 ||
                            strcmp(argv[6], "world-delete") == 0)) {
        /* SELECT WORLD screens over a staged slot table: a saved world, a
           migrated one, a created-but-unsaved one, a damaged one and an
           empty slot, so every row style is on one capture. Staged in the
           cache the renderer reads; nothing touches the save directory. */
        WorldMenu *wm = &game.world_menu;
        static const struct {
            uint8_t state;
            uint32_t seed;
            const char *name;
        } staged[WORLD_SLOT_COUNT] = {
            {WORLD_SLOT_READY, 3735928559u, "MY WORLD"},
            {WORLD_SLOT_READY, 1234567u, "STONE VALLEY"},
            {WORLD_SLOT_FRESH, 4294967295u, "SNOW PEAKS 2"},
            {WORLD_SLOT_DAMAGED, 99u, "OLD BACKUP"},
            {WORLD_SLOT_EMPTY, 0u, ""},
        };
        game.main_menu = 1;
        game.main_menu_has_save = 1;
        for (int i = 0; i < WORLD_SLOT_COUNT; ++i) {
            wm->slots[i].state = staged[i].state;
            wm->slots[i].seed = staged[i].seed;
            snprintf(wm->slots[i].name, sizeof(wm->slots[i].name), "%s",
                     staged[i].name);
        }
        wm->screen = WORLD_SCREEN_LIST;
        wm->list_index = 1;
        if (strcmp(argv[6], "world-create") == 0 ||
            strcmp(argv[6], "world-edit") == 0) {
            wm->screen = WORLD_SCREEN_CREATE;
            wm->slot = 4;
            wm->seed = 2862933555u;
            wm->game_mode = GAME_MODE_SURVIVAL;
            wm->row = CREATE_ROW_CREATE;
            snprintf(wm->name, sizeof(wm->name), "%s", "OAK HILLS");
            if (strcmp(argv[6], "world-edit") == 0) {
                /* Letter picker mid-word: the fixed-width field padded with
                   spaces, the cursor lit on the next letter. */
                wm->row = CREATE_ROW_NAME;
                wm->editing = 1;
                snprintf(wm->name, sizeof(wm->name), "%-*s", WORLD_NAME_LIMIT,
                         "OAK HILLS 2");
                wm->cursor = 11;
            }
        } else if (strcmp(argv[6], "world-delete") == 0) {
            wm->screen = WORLD_SCREEN_DELETE;
            wm->slot = 1;
            wm->row = 1;
        }
    } else if (argc > 6 && strcmp(argv[6], "settings") == 0) {
        /* Startup menu's settings page. */
        game.main_menu = 1;
        game.main_menu_has_save = 1;
        game.main_menu_settings = 1;
        game.main_menu_index = 2;
    } else if (argc > 6) {
        const int scene_result = preview_setup_scene(&game, argv[6]);
        if (scene_result < 0) {
            free(fb.pixels);
            game_free(&game);
            return scene_result == -1 ? 8 : 9;
        }
    }
    if (argc > 12 && strtof(argv[12], NULL) > 0.0f)
        game.y = strtof(argv[12], NULL) + PLAYER_EYE_HEIGHT;
    /* Diagnostic: with MINENANO_PROBE set, say where the camera ended up and
       what the light volume holds there. This is what turned "the torch is in
       the scene but nothing changed" into a number. Off by default so a normal
       capture writes nothing to stderr. */
    if (getenv("MINENANO_PROBE")) {
        uint8_t lv = 0;
        const int ok = game.world &&
                       world_get_light(game.world, (int)game.x, (int)game.y,
                                       (int)game.z, &lv) == WORLD_ACCESS_OK;
        (void)fprintf(stderr,
                      "probe: lighting=%d world=%d eye=(%.1f,%.1f,%.1f) "
                      "light=%s sky=%d block=%d\n",
                      (int)game.settings.lighting, game.world != NULL,
                      (double)game.x, (double)game.y, (double)game.z,
                      ok ? "ok" : "n/a", ok ? (lv >> 4) & 0x0f : -1,
                      ok ? lv & 0x0f : -1);
    }
    voxel_renderer_draw(&fb, &game);
    if (visual_catalog && visual_catalog[0])
        (void)fprintf(stderr, "visual_catalog_loaded_bytes=%u\n",
                      voxel_renderer_visual_catalog_bytes());
    FILE *output = fopen(argv[1], "wb");
    if (!output) { free(fb.pixels); return 5; }
    (void)fprintf(output, "P6\n%d %d\n255\n", fb.width, fb.height);
    for (size_t i = 0; i < (size_t)fb.width * fb.height; ++i) {
        const unsigned char rgb[3] = {
            (unsigned char)(fb.pixels[i] >> 16),
            (unsigned char)(fb.pixels[i] >> 8),
            (unsigned char)fb.pixels[i]
        };
        if (fwrite(rgb, sizeof(rgb), 1, output) != 1) {
            fclose(output); free(fb.pixels); return 6;
        }
    }
    fclose(output);
    game_free(&game);
    free(fb.pixels);
    return 0;
}
