/* Conditional section-entry vertical occupancy: sectionentryab.
 * A = current (section skip ON, entry-vertical OFF).
 * B = section skip ON + entry-vertical ON.
 * Gate: 0 px over 12 scenes + synthetic section-decision rays + ray equivalence.
 * Usage: section_entry_ab atlas [scene] [res] */
#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"
#include "world.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define SEED 0x51ed2701u
#define DAY_PHASE 0.35f
static void recenter(Game *g) {
    world_request_window(g->world, ((int)g->x) >> 4, ((int)g->z) >> 4);
    for (int i = 0; i < 300000; ++i) {
        WorldStepResult r = game_world_stream_step(g);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (g->lod) {
        lod_request_window(g->lod, (int)g->x, (int)g->z);
        for (int i = 0; i < 100000; ++i) if (!lod_stream_step(g->lod)) break;
    }
}
/* FASE7: rays exercising only the section-entry decision (marched via
   debug_cast OFF vs ON, hits must match). */
typedef struct { const char *n; float rx, ry, rz; } SR;
static int synthetic(Game *g) {
    static const SR rays[] = {
        {"above-desc", 0.5f, -0.25f, 0.7f}, {"above-asc", 0.4f, 0.3f, 0.6f},
        {"below-asc", -0.5f, 0.28f, 0.6f}, {"below-desc", 0.3f, -0.35f, -0.6f},
        {"level", 1.0f, 0.0f, 0.15f}, {"tang-max", 1.0f, -0.001f, 0.0f},
        {"tang-min", 1.0f, 0.001f, 0.0f}, {"near-vert-dn", 0.03f, -1.0f, 0.02f},
        {"near-vert-up", -0.02f, 1.0f, 0.03f}, {"vert-dn", 0.0f, -1.0f, 0.0f},
        {"vert-up", 0.0f, 1.0f, 0.0f}, {"diag-neg", -0.6f, -0.4f, -0.5f},
        {"graze-x", 1.0f, 0.002f, 0.003f}, {"graze-z", 0.002f, -0.002f, 1.0f},
    };
    static const char *scenes[] = {"far","high","sky","border","descending","water","flat","low"};
    int fail = 0, tot = 0;
    for (size_t si = 0; si < sizeof(scenes)/sizeof(scenes[0]); ++si) {
        if (!preview_setup_scene(g, scenes[si])) continue;
        recenter(g);
        for (size_t ri = 0; ri < sizeof(rays)/sizeof(rays[0]); ++ri) {
            uint8_t b0=0,b1=0; int a0=0,a1=0,s0=0,s1=0; float d0=0,d1=0;
            int x0=0,y0=0,z0=0,x1=0,y1=0,z1=0;
            voxel_renderer_set_section_entry_vertical(0);
            int r0 = voxel_renderer_debug_cast(g, rays[ri].rx, rays[ri].ry, rays[ri].rz, 0,
                &b0,&a0,&s0,&d0,&x0,&y0,&z0);
            voxel_renderer_set_section_entry_vertical(1);
            int r1 = voxel_renderer_debug_cast(g, rays[ri].rx, rays[ri].ry, rays[ri].rz, 0,
                &b1,&a1,&s1,&d1,&x1,&y1,&z1);
            voxel_renderer_set_section_entry_vertical(0);
            ++tot;
            if (r0!=r1||b0!=b1||a0!=a1||s0!=s1||x0!=x1||y0!=y1||z0!=z1||
                (r0 && fabsf(d0-d1)>1e-3f)) {
                fprintf(stderr,"FAIL syn %s/%s off(%d %u %d %d %.4f %d,%d,%d) on(%d %u %d %d %.4f %d,%d,%d)\n",
                    scenes[si],rays[ri].n,r0,b0,a0,s0,d0,x0,y0,z0,r1,b1,a1,s1,d1,x1,y1,z1);
                ++fail;
            }
        }
    }
    printf("synthetic: %d rays, %d failures\n", tot, fail);
    return fail != 0;
}
int main(int argc, char **argv) {
    if (argc < 2) return 2;
    const char *only = argc > 2 ? argv[2] : "all";
    const int res = argc > 3 ? atoi(argv[3]) : 240;
    if (!voxel_renderer_load_atlas(argv[1])) return 3;
    static const char *scenes[] = {"down","sky","flat","low","far","high","water","seam","region","worldgen","border","descending"};
    int nsc = 12;
    Game game; memset(&game,0,sizeof(game));
    if (!game_init(&game, SEED)) return 7;
    game.day_phase = DAY_PHASE; game.settings.render_dist = 2;
    voxel_renderer_set_size(res,res);
    Fbdev fb = {0}; fb.width = voxel_renderer_width(); fb.height = voxel_renderer_height();
    size_t count = (size_t)fb.width*fb.height;
    fb.pixels = calloc(count,sizeof(uint32_t));
    uint32_t *fa = malloc(count*sizeof(uint32_t)), *fbb = malloc(count*sizeof(uint32_t));
    if (!fb.pixels||!fa||!fbb) return 4;
    voxel_renderer_set_ray_budget(240,96.0f,96.0f);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_lod_enabled(1);
    voxel_renderer_set_hud_enabled(0);
    voxel_renderer_set_vertical_skip(0);
    if (synthetic(&game)) return 1;
    int failed = 0;
    for (int si = 0; si < nsc; ++si) {
        const char *sc = scenes[si];
        if (strcmp(only,"all") && strcmp(only,sc)) continue;
        if (!preview_setup_scene(&game, sc)) return 8;
        recenter(&game);
        LodStats sa, sb;
        voxel_renderer_set_section_entry_vertical(0);
        voxel_renderer_reset_lod_stats(); voxel_renderer_set_lod_stats(1);
        voxel_renderer_draw(&fb,&game);
        voxel_renderer_set_lod_stats(0); voxel_renderer_get_lod_stats(&sa);
        memcpy(fa,fb.pixels,count*sizeof(uint32_t));
        voxel_renderer_set_section_entry_vertical(1);
        voxel_renderer_reset_lod_stats(); voxel_renderer_set_lod_stats(1);
        voxel_renderer_draw(&fb,&game);
        voxel_renderer_set_lod_stats(0); voxel_renderer_get_lod_stats(&sb);
        memcpy(fbb,fb.pixels,count*sizeof(uint32_t));
        voxel_renderer_set_section_entry_vertical(0);
        size_t diff = 0; for (size_t i=0;i<count;++i) if(fa[i]!=fbb[i]) ++diff;
        long long dc = (long long)sb.cells[0]-(long long)sa.cells[0];
        printf("%-11s px %5llu | cells %8llu->%8llu (%+8lld) | entries %llu tests %llu skips %llu fb %llu saved %llu | ssk %llu->%llu | %s\n",
            sc,(unsigned long long)diff,(unsigned long long)sa.cells[0],(unsigned long long)sb.cells[0],dc,
            (unsigned long long)sb.section_entries,(unsigned long long)sb.vertical_pool,
            (unsigned long long)sb.vertical_skips,(unsigned long long)sb.entry_fallbacks,
            (unsigned long long)sb.entry_cells_saved,
            (unsigned long long)sa.section_skips,(unsigned long long)sb.section_skips,
            diff==0?"identical":"DIFFERS");
        if (diff) {
            char pa[256],pb[256];
            snprintf(pa,sizeof(pa),"build/secent-%s-%d-a.ppm",sc,res);
            snprintf(pb,sizeof(pb),"build/secent-%s-%d-b.ppm",sc,res);
            FILE *f=fopen(pa,"wb");
            if(f){fprintf(f,"P6\n%d %d\n255\n",fb.width,fb.height);
                for(size_t i=0;i<count;++i){fputc((fa[i]>>16)&255,f);fputc((fa[i]>>8)&255,f);fputc(fa[i]&255,f);}fclose(f);}
            f=fopen(pb,"wb");
            if(f){fprintf(f,"P6\n%d %d\n255\n",fb.width,fb.height);
                for(size_t i=0;i<count;++i){fputc((fbb[i]>>16)&255,f);fputc((fbb[i]>>8)&255,f);fputc(fbb[i]&255,f);}fclose(f);}
            failed = 1;
        }
        if (!failed && (strcmp(sc,"sky")==0||strcmp(sc,"high")==0||strcmp(sc,"border")==0)) {
            if (sb.vertical_skips==0) {fprintf(stderr,"FAIL %s: never skipped\n",sc);failed=1;}
            if (sb.cells[0]>=sa.cells[0]) {fprintf(stderr,"FAIL %s: no cells removed\n",sc);failed=1;}
        }
        /* FASE9 conceptual gate: tests must track entries, not cells. */
        if (!failed && sb.vertical_pool > sb.cells[0]) {
            fprintf(stderr,"FAIL %s: tests %llu exceed cells %llu (voxel-rate test)\n",sc,
                (unsigned long long)sb.vertical_pool,(unsigned long long)sb.cells[0]);
            failed = 1;
        }
        if (strcmp(sc,"far")==0||strcmp(sc,"high")==0||strcmp(sc,"sky")==0||strcmp(sc,"descending")==0||strcmp(sc,"water")==0) {
            char pa[256],pb[256],pd[256];
            snprintf(pa,sizeof(pa),"build/secent-ev-%s-%d-before.ppm",sc,res);
            snprintf(pb,sizeof(pb),"build/secent-ev-%s-%d-after.ppm",sc,res);
            snprintf(pd,sizeof(pd),"build/secent-ev-%s-%d-diff.ppm",sc,res);
            FILE *f=fopen(pa,"wb");
            if(f){fprintf(f,"P6\n%d %d\n255\n",fb.width,fb.height);
                for(size_t i=0;i<count;++i){fputc((fa[i]>>16)&255,f);fputc((fa[i]>>8)&255,f);fputc(fa[i]&255,f);}fclose(f);}
            f=fopen(pb,"wb");
            if(f){fprintf(f,"P6\n%d %d\n255\n",fb.width,fb.height);
                for(size_t i=0;i<count;++i){fputc((fbb[i]>>16)&255,f);fputc((fbb[i]>>8)&255,f);fputc(fbb[i]&255,f);}fclose(f);}
            f=fopen(pd,"wb");
            if(f){fprintf(f,"P6\n%d %d\n255\n",fb.width,fb.height);
                for(size_t i=0;i<count;++i){if(fa[i]!=fbb[i]){fputc(255,f);fputc(0,f);fputc(255,f);}else{fputc(0,f);fputc(0,f);fputc(0,f);}}fclose(f);}
        }
    }
    free(fa);free(fbb);free(fb.pixels);game_free(&game);voxel_renderer_shutdown();
    if (failed) {fputs("sectionentryab FAILED\n",stderr);return 1;}
    puts("sectionentryab passed");
    return 0;
}
