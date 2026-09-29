/* COLUMN RANGE AIR SKIP — gate automatizado (PROTOTIPO, default OFF).
 * A = atual shipping (section skip ON, entry-vertical ON, vsim OFF, colrange OFF).
 * B = A + column-range ON.
 * Gate: 0 px sobre >=12 cenas preview_scenes a 240x240 FAR shipping config.
 * Cobertura: ceu/plano/montanha/cave/overhang/arvore/estrutura/agua/bordas
 *   chunk-secao/horizontal/vertical/cima/baixo/negativas via cenas + raios
 *   sinteticos (debug_cast OFF vs ON).
 * Metricas: cells orig vs exp, skips, len medio/p95/p99, % walk eliminado.
 * Custo: A/B intercalado host (nao sequencial), mediana/p95/p99/max,
 *   multiplas seeds + custo metadado (derivacao full-scan).
 * Teste edit: render->break->render->place->render, ocupado fora = FAIL.
 * Uso: column_range_gate atlas [scene] [res]
 */
#include "fbdev.h"
#include "game.h"
#include "lod.h"
#include "preview_scenes.h"
#include "voxel_renderer.h"
#include "world.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static uint64_t now_ns(void) {
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart && !QueryPerformanceFrequency(&f)) return 0;
    if (!QueryPerformanceCounter(&c)) return 0;
    uint64_t s = (uint64_t)(c.QuadPart / f.QuadPart);
    uint64_t r = (uint64_t)(c.QuadPart % f.QuadPart);
    return s * 1000000000u + r * 1000000000u / (uint64_t)f.QuadPart;
}
#else
#include <time.h>
static uint64_t now_ns(void) {
    struct timespec v;
    if (clock_gettime(CLOCK_MONOTONIC, &v) != 0) return 0;
    return (uint64_t)v.tv_sec * 1000000000u + (uint64_t)v.tv_nsec;
}
#endif

#define SEED_MAIN 0x51ed2701u
#define DAY_PHASE 0.35f

static void recenter(Game *g) {
    world_request_window(g->world, ((int)g->x) >> 4, ((int)g->z) >> 4);
    for (int i = 0; i < 300000; ++i) {
        WorldStepResult r = game_load_progress(g);
        if (r == WORLD_STEP_READY || r == WORLD_STEP_ERROR) break;
    }
    if (g->lod) {
        lod_request_window(g->lod, (int)g->x, (int)g->z);
        for (int i = 0; i < 100000; ++i) if (!lod_stream_step(g->lod)) break;
    }
}

static void shipping_config(void) {
    voxel_renderer_set_ray_budget(240, 96.0f, 96.0f);
    voxel_renderer_set_section_skip(1);
    voxel_renderer_set_lod1_section_skip(1);
    voxel_renderer_set_lod_enabled(1);
    voxel_renderer_set_hud_enabled(0);
    voxel_renderer_set_vertical_skip(0);
    voxel_renderer_set_section_entry_vertical(1);
    voxel_renderer_set_occ_cache(1);
    voxel_renderer_set_occ_check(0);
    voxel_renderer_set_column_range_skip(0);
}

static int cmp_u64(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}
static uint64_t pct_u64(uint64_t *v, int n, double p) {
    if (n <= 0) return 0;
    qsort(v, (size_t)n, sizeof(uint64_t), cmp_u64);
    int idx = (int)ceil(p * (double)n) - 1;
    if (idx < 0) idx = 0;
    if (idx >= n) idx = n - 1;
    return v[idx];
}
static uint64_t median_u64(uint64_t *v, int n) {
    if (n <= 0) return 0;
    qsort(v, (size_t)n, sizeof(uint64_t), cmp_u64);
    if (n & 1) return v[n / 2];
    return (v[n / 2 - 1] + v[n / 2]) / 2;
}

/* Metadado: col_min/max vs oraculo brute-force sobre a janela residente. */
static int audit_metadata(Game *g) {
    int ox, oz;
    world_window_origin(g->world, &ox, &oz);
    int checked = 0, failed = 0;
    for (int dz = 0; dz < 5; ++dz) {
        for (int dx = 0; dx < 5; ++dx) {
            WorldColumnView view;
            if (world_resolve_column(g->world, ox + dx, oz + dz, &view) !=
                WORLD_ACCESS_OK)
                continue;
            if (!view.col_min || !view.col_max) {
                fprintf(stderr, "FAIL meta: NULL col pointers\n");
                return 1;
            }
            if (!view.blocks) {
                fprintf(stderr, "FAIL meta: NULL blocks\n");
                return 1;
            }
            for (int lz = 0; lz < 16; ++lz) {
                for (int lx = 0; lx < 16; ++lx) {
                    int idx = lz * 16 + lx;
                    int lo = WORLD_HEIGHT, hi = -1;
                    for (int y = 0; y < WORLD_HEIGHT; ++y) {
                        size_t bi = (size_t)(y >> 4) * 4096u +
                                    (size_t)(y & 15) * 256u +
                                    (size_t)lz * 16u + (size_t)lx;
                        if (view.blocks[bi] != 0) {
                            if (y < lo) lo = y;
                            if (y > hi) hi = y;
                        }
                    }
                    ++checked;
                    int cmin = (int)view.col_min[idx];
                    int cmax = (int)view.col_max[idx];
                    if (hi < 0) {
                        /* Vazia: sentinela min>max. */
                        if (!(cmin > cmax)) {
                            fprintf(stderr,
                                    "FAIL meta col(%d,%d) xz(%d,%d): vazia "
                                    "mas [%d,%d]\n",
                                    ox + dx, oz + dz, lx, lz, cmin, cmax);
                            ++failed;
                        }
                    } else {
                        /* Ocupada: [cmin,cmax] deve ser superconjunto do
                           verdadeiro [lo,hi] (igual apos derivacao, super
                           apos never-shrink). Fora = vazio certificado. */
                        if (cmin > lo || cmax < hi) {
                            fprintf(stderr,
                                    "FAIL meta col(%d,%d) xz(%d,%d): "
                                    "cert [%d,%d] nao cobre [%d,%d]\n",
                                    ox + dx, oz + dz, lx, lz, cmin, cmax,
                                    lo, hi);
                            ++failed;
                        }
                        if (cmin < 0 || cmax > 127 || cmin > cmax) {
                            fprintf(stderr,
                                    "FAIL meta col(%d,%d) xz(%d,%d): "
                                    "faixa invalida [%d,%d]\n",
                                    ox + dx, oz + dz, lx, lz, cmin, cmax);
                            ++failed;
                        }
                        /* Prova fora=vazio: cada y fora deve ser ar. */
                        for (int y = 0; y < WORLD_HEIGHT; ++y) {
                            if (y >= cmin && y <= cmax) continue;
                            size_t bi = (size_t)(y >> 4) * 4096u +
                                        (size_t)(y & 15) * 256u +
                                        (size_t)lz * 16u + (size_t)lx;
                            if (view.blocks[bi] != 0) {
                                fprintf(stderr,
                                        "FAIL meta ocupado fora col(%d,%d) "
                                        "xz(%d,%d) y=%d fora [%d,%d]\n",
                                        ox + dx, oz + dz, lx, lz, y, cmin,
                                        cmax);
                                ++failed;
                                break;
                            }
                        }
                    }
                }
            }
        }
    }
    printf("metadata: %d slices (x,z) checked\n", checked);
    return failed != 0;
}

typedef struct { const char *n; float rx, ry, rz; } SR;

/* Raios sinteticos: horizontal/vertical/cima/baixo/negativas/grazing/bordas. */
static int synthetic(Game *g) {
    static const SR rays[] = {
        {"h-x", 1.0f, 0.0f, 0.0f},
        {"h-z", 0.0f, 0.0f, 1.0f},
        {"h-neg", -1.0f, 0.0f, -0.001f},
        {"h-diag", 0.7f, 0.0f, -0.7f},
        {"v-dn", 0.0f, -1.0f, 0.0f},
        {"v-up", 0.0f, 1.0f, 0.0f},
        {"near-v-dn", 0.03f, -1.0f, 0.02f},
        {"near-v-up", -0.02f, 1.0f, 0.03f},
        {"up", 0.4f, 0.3f, 0.6f},
        {"down", 0.5f, -0.25f, 0.7f},
        {"down-neg", -0.6f, -0.4f, -0.5f},
        {"up-neg", -0.5f, 0.28f, -0.6f},
        {"graze-x", 1.0f, 0.002f, 0.003f},
        {"graze-z", 0.002f, -0.002f, 1.0f},
        {"graze-y", 0.001f, -1.0f, 0.001f},
        {"tang", 1.0f, -0.001f, 0.0f},
        {"diag-pos", 0.5f, -0.3f, 0.7f},
        {"diag-neg", -0.6f, 0.4f, -0.5f},
    };
    /* Cenas cobrem: ceu(sky), plano(flat), montanha(high/far),
       cave/overhang(worldgen), arvore(forest), estrutura(worldgen),
       agua(water), bordas chunk-secao(seam/region/border). */
    static const char *scenes[] = {"far",   "high",  "sky",   "flat",
                                   "low",   "water", "seam",  "region",
                                   "worldgen", "border", "descending",
                                   "down",  "forest"};
    int fail = 0, tot = 0;
    for (size_t si = 0; si < sizeof(scenes) / sizeof(scenes[0]); ++si) {
        if (!preview_setup_scene(g, scenes[si])) continue;
        recenter(g);
        if (audit_metadata(g)) {
            fprintf(stderr, "FAIL syn meta %s\n", scenes[si]);
            return 1;
        }
        for (size_t ri = 0; ri < sizeof(rays) / sizeof(rays[0]); ++ri) {
            uint8_t b0 = 0, b1 = 0;
            int a0 = 0, a1 = 0, s0 = 0, s1 = 0;
            float d0 = 0, d1 = 0;
            int x0 = 0, y0 = 0, z0 = 0, x1 = 0, y1 = 0, z1 = 0;
            voxel_renderer_set_column_range_skip(0);
            int r0 = voxel_renderer_debug_cast(
                g, rays[ri].rx, rays[ri].ry, rays[ri].rz, 0, &b0, &a0, &s0,
                &d0, &x0, &y0, &z0);
            voxel_renderer_set_column_range_skip(1);
            int r1 = voxel_renderer_debug_cast(
                g, rays[ri].rx, rays[ri].ry, rays[ri].rz, 0, &b1, &a1, &s1,
                &d1, &x1, &y1, &z1);
            voxel_renderer_set_column_range_skip(0);
            ++tot;
            if (r0 != r1 || b0 != b1 || a0 != a1 || s0 != s1 || x0 != x1 ||
                y0 != y1 || z0 != z1 || (r0 && fabsf(d0 - d1) > 1e-3f)) {
                fprintf(stderr,
                        "FAIL syn %s/%s off(%d %u %d %d %.4f %d,%d,%d) "
                        "on(%d %u %d %d %.4f %d,%d,%d)\n",
                        scenes[si], rays[ri].n, r0, b0, a0, s0, d0, x0, y0,
                        z0, r1, b1, a1, s1, d1, x1, y1, z1);
                ++fail;
            }
        }
    }
    printf("synthetic: %d rays, %d failures\n", tot, fail);
    return fail != 0;
}

static uint32_t max_channel_delta(uint32_t a, uint32_t b) {
    int dr = abs((int)((a >> 16) & 255u) - (int)((b >> 16) & 255u));
    int dg = abs((int)((a >> 8) & 255u) - (int)((b >> 8) & 255u));
    int db = abs((int)(a & 255u) - (int)(b & 255u));
    int m = dr;
    if (dg > m) m = dg;
    if (db > m) m = db;
    return (uint32_t)m;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s atlas [scene] [res]\n", argv[0]);
        return 2;
    }
    const char *only = argc > 2 ? argv[2] : "all";
    const int res = argc > 3 ? atoi(argv[3]) : 240;
    if (!voxel_renderer_load_atlas(argv[1])) return 3;

    static const char *scenes[] = {"down",  "sky",   "flat",  "low",
                                   "far",   "high",  "water", "seam",
                                   "region", "worldgen", "border",
                                   "descending", "forest"};
    int nsc = (int)(sizeof(scenes) / sizeof(scenes[0]));

    Game game;
    memset(&game, 0, sizeof(game));
    if (!game_init(&game, SEED_MAIN)) return 7;
    game.day_phase = DAY_PHASE;
    game.settings.render_dist = 2;
    voxel_renderer_set_size(res, res);
    Fbdev fb = {0};
    fb.width = voxel_renderer_width();
    fb.height = voxel_renderer_height();
    size_t count = (size_t)fb.width * (size_t)fb.height;
    fb.pixels = calloc(count, sizeof(uint32_t));
    uint32_t *fa = malloc(count * sizeof(uint32_t));
    uint32_t *fbb = malloc(count * sizeof(uint32_t));
    if (!fb.pixels || !fa || !fbb) return 4;
    shipping_config();

    if (synthetic(&game)) {
        fprintf(stderr, "column_range_gate: synthetic FAILED\n");
        return 1;
    }

    FILE *csv = fopen("build/column_range_ab.csv", "w");
    if (csv) {
        fprintf(csv,
                "scene,res,px_diff,max_delta,cells_a,cells_b,dcells,"
                "skips,saved,pool,hits,avg_len,p95_len,p99_len,max_len,"
                "hit_px_a,hit_px_b,miss_budget_a,miss_budget_b,"
                "ssk_a,ssk_b,occ_stale_b\n");
    }

    int failed = 0;
    uint64_t tot_cells_a = 0, tot_cells_b = 0, tot_saved = 0, tot_skips = 0;
    uint64_t tot_pool = 0, tot_hits = 0;
    uint32_t g_hist[65];
    memset(g_hist, 0, sizeof(g_hist));
    uint64_t g_len_total = 0;
    uint32_t g_len_max = 0;

    for (int si = 0; si < nsc; ++si) {
        const char *sc = scenes[si];
        if (strcmp(only, "all") && strcmp(only, sc)) continue;
        if (!preview_setup_scene(&game, sc)) {
            fprintf(stderr, "scene %s unavailable\n", sc);
            return 8;
        }
        recenter(&game);
        if (audit_metadata(&game)) {
            fprintf(stderr, "FAIL meta %s\n", sc);
            failed = 1;
        }
        LodStats sa, sb;
        voxel_renderer_set_column_range_skip(0);
        voxel_renderer_set_occ_check(0);
        voxel_renderer_reset_lod_stats();
        voxel_renderer_set_lod_stats(1);
        voxel_renderer_draw(&fb, &game);
        voxel_renderer_set_lod_stats(0);
        voxel_renderer_get_lod_stats(&sa);
        memcpy(fa, fb.pixels, count * sizeof(uint32_t));

        voxel_renderer_set_column_range_skip(1);
        voxel_renderer_set_occ_check(1);
        voxel_renderer_reset_lod_stats();
        voxel_renderer_set_lod_stats(1);
        voxel_renderer_draw(&fb, &game);
        voxel_renderer_set_lod_stats(0);
        voxel_renderer_get_lod_stats(&sb);
        memcpy(fbb, fb.pixels, count * sizeof(uint32_t));
        voxel_renderer_set_column_range_skip(0);
        voxel_renderer_set_occ_check(0);

        size_t diff = 0;
        uint32_t maxd = 0;
        size_t first = (size_t)-1;
        for (size_t i = 0; i < count; ++i) {
            if (fa[i] != fbb[i]) {
                if (first == (size_t)-1) first = i;
                ++diff;
                uint32_t d = max_channel_delta(fa[i], fbb[i]);
                if (d > maxd) maxd = d;
            }
        }
        long long dc = (long long)sb.cells[0] - (long long)sa.cells[0];
        /* Len stats desta cena (hist B). */
        double avg = 0;
        {
            uint64_t n = 0, tot = 0;
            for (int i = 0; i < 65; ++i) {
                n += sb.colrange_len_hist[i];
                tot += (uint64_t)sb.colrange_len_hist[i] * (uint64_t)i;
            }
            if (n) avg = (double)tot / (double)n;
        }
        /* p95/p99 desta cena via hist expandido (cap 4096). */
        uint64_t p95 = 0, p99 = 0;
        {
            uint64_t n = 0;
            for (int i = 0; i < 65; ++i) n += sb.colrange_len_hist[i];
            if (n) {
                uint64_t acc = 0;
                uint64_t t95 = (uint64_t)ceil(0.95 * (double)n);
                uint64_t t99 = (uint64_t)ceil(0.99 * (double)n);
                if (t95 < 1) t95 = 1;
                if (t99 < 1) t99 = 1;
                for (int i = 0; i < 65; ++i) {
                    acc += sb.colrange_len_hist[i];
                    if (!p95 && acc >= t95) p95 = (uint64_t)i;
                    if (!p99 && acc >= t99) p99 = (uint64_t)i;
                }
            }
        }
        printf("%-11s px %5llu maxd %3u | cells %8llu->%8llu (%+8lld) | "
               "skips %6llu saved %8llu pool %8llu hits %8llu avg %.2f "
               "p95 %llu p99 %llu max %u | hitpx %llu->%llu | ssk %llu->%llu "
               "| occ_stale %llu | %s\n",
               sc, (unsigned long long)diff, maxd,
               (unsigned long long)sa.cells[0],
               (unsigned long long)sb.cells[0], dc,
               (unsigned long long)sb.colrange_skips,
               (unsigned long long)sb.colrange_cells_saved,
               (unsigned long long)sb.colrange_pool,
               (unsigned long long)sb.colrange_hits, avg,
               (unsigned long long)p95, (unsigned long long)p99,
               sb.colrange_len_max,
               (unsigned long long)sa.lod0_hit_pixels,
               (unsigned long long)sb.lod0_hit_pixels,
               (unsigned long long)sa.section_skips,
               (unsigned long long)sb.section_skips,
               (unsigned long long)sb.occ_stale,
               diff == 0 ? "identical" : "DIFFERS");
        if (csv) {
            fprintf(csv,
                    "%s,%d,%llu,%u,%llu,%llu,%lld,%llu,%llu,%llu,%llu,%.3f,"
                    "%llu,%llu,%u,%llu,%llu,%llu,%llu,%llu,%llu,%llu\n",
                    sc, res, (unsigned long long)diff, maxd,
                    (unsigned long long)sa.cells[0],
                    (unsigned long long)sb.cells[0], dc,
                    (unsigned long long)sb.colrange_skips,
                    (unsigned long long)sb.colrange_cells_saved,
                    (unsigned long long)sb.colrange_pool,
                    (unsigned long long)sb.colrange_hits, avg,
                    (unsigned long long)p95, (unsigned long long)p99,
                    sb.colrange_len_max,
                    (unsigned long long)sa.lod0_hit_pixels,
                    (unsigned long long)sb.lod0_hit_pixels,
                    (unsigned long long)sa.miss_budget,
                    (unsigned long long)sb.miss_budget,
                    (unsigned long long)sa.section_skips,
                    (unsigned long long)sb.section_skips,
                    (unsigned long long)sb.occ_stale);
            fflush(csv);
        }
        tot_cells_a += sa.cells[0];
        tot_cells_b += sb.cells[0];
        tot_saved += sb.colrange_cells_saved;
        tot_skips += sb.colrange_skips;
        tot_pool += sb.colrange_pool;
        tot_hits += sb.colrange_hits;
        for (int i = 0; i < 65; ++i) g_hist[i] += sb.colrange_len_hist[i];
        g_len_total += sb.colrange_len_total;
        if (sb.colrange_len_max > g_len_max)
            g_len_max = sb.colrange_len_max;

        if (diff) {
            char pa[256], pb[256], pd[256];
            snprintf(pa, sizeof(pa), "build/colrange-%s-%d-a.ppm", sc, res);
            snprintf(pb, sizeof(pb), "build/colrange-%s-%d-b.ppm", sc, res);
            snprintf(pd, sizeof(pd), "build/colrange-%s-%d-diff.ppm", sc,
                     res);
            FILE *f = fopen(pa, "wb");
            if (f) {
                fprintf(f, "P6\n%d %d\n255\n", fb.width, fb.height);
                for (size_t i = 0; i < count; ++i) {
                    fputc((int)((fa[i] >> 16) & 255u), f);
                    fputc((int)((fa[i] >> 8) & 255u), f);
                    fputc((int)(fa[i] & 255u), f);
                }
                fclose(f);
            }
            f = fopen(pb, "wb");
            if (f) {
                fprintf(f, "P6\n%d %d\n255\n", fb.width, fb.height);
                for (size_t i = 0; i < count; ++i) {
                    fputc((int)((fbb[i] >> 16) & 255u), f);
                    fputc((int)((fbb[i] >> 8) & 255u), f);
                    fputc((int)(fbb[i] & 255u), f);
                }
                fclose(f);
            }
            f = fopen(pd, "wb");
            if (f) {
                fprintf(f, "P6\n%d %d\n255\n", fb.width, fb.height);
                for (size_t i = 0; i < count; ++i) {
                    if (fa[i] != fbb[i]) {
                        fputc(255, f);
                        fputc(0, f);
                        fputc(255, f);
                    } else {
                        fputc(0, f);
                        fputc(0, f);
                        fputc(0, f);
                    }
                }
                fclose(f);
            }
            failed = 1;
        }
        if (sb.occ_stale != 0) {
            fprintf(stderr, "FAIL %s: occ_stale %llu\n", sc,
                    (unsigned long long)sb.occ_stale);
            failed = 1;
        }
        if (sa.miss_budget != 0 || sb.miss_budget != 0) {
            fprintf(stderr,
                    "NOTE %s: budget miss a=%llu b=%llu (reach differs)\n",
                    sc, (unsigned long long)sa.miss_budget,
                    (unsigned long long)sb.miss_budget);
        }
        if (sa.lod0_hit_pixels != sb.lod0_hit_pixels) {
            fprintf(stderr,
                    "FAIL %s: hit pixels %llu vs %llu (hit perdido)\n", sc,
                    (unsigned long long)sa.lod0_hit_pixels,
                    (unsigned long long)sb.lod0_hit_pixels);
            failed = 1;
        }
        /* Evidencia visual mesmo quando identico (far/high/sky/desc/water). */
        if (strcmp(sc, "far") == 0 || strcmp(sc, "high") == 0 ||
            strcmp(sc, "sky") == 0 || strcmp(sc, "descending") == 0 ||
            strcmp(sc, "water") == 0) {
            char pa[256], pb[256], pd[256];
            snprintf(pa, sizeof(pa), "build/colrange-ev-%s-%d-before.ppm",
                     sc, res);
            snprintf(pb, sizeof(pb), "build/colrange-ev-%s-%d-after.ppm",
                     sc, res);
            snprintf(pd, sizeof(pd), "build/colrange-ev-%s-%d-diff.ppm", sc,
                     res);
            FILE *f = fopen(pa, "wb");
            if (f) {
                fprintf(f, "P6\n%d %d\n255\n", fb.width, fb.height);
                for (size_t i = 0; i < count; ++i) {
                    fputc((int)((fa[i] >> 16) & 255u), f);
                    fputc((int)((fa[i] >> 8) & 255u), f);
                    fputc((int)(fa[i] & 255u), f);
                }
                fclose(f);
            }
            f = fopen(pb, "wb");
            if (f) {
                fprintf(f, "P6\n%d %d\n255\n", fb.width, fb.height);
                for (size_t i = 0; i < count; ++i) {
                    fputc((int)((fbb[i] >> 16) & 255u), f);
                    fputc((int)((fbb[i] >> 8) & 255u), f);
                    fputc((int)(fbb[i] & 255u), f);
                }
                fclose(f);
            }
            f = fopen(pd, "wb");
            if (f) {
                fprintf(f, "P6\n%d %d\n255\n", fb.width, fb.height);
                for (size_t i = 0; i < count; ++i) {
                    if (fa[i] != fbb[i]) {
                        fputc(255, f);
                        fputc(0, f);
                        fputc(255, f);
                    } else {
                        fputc(0, f);
                        fputc(0, f);
                        fputc(0, f);
                    }
                }
                fclose(f);
            }
        }
    }
    if (csv) fclose(csv);

    /* Eficacia agregada: quanto dos 81.8% desaparece? */
    {
        uint64_t n = 0;
        for (int i = 0; i < 65; ++i) n += g_hist[i];
        double avg = n ? (double)g_len_total / (double)n : 0.0;
        uint64_t p95 = 0, p99 = 0, acc = 0;
        uint64_t t95 = n ? (uint64_t)ceil(0.95 * (double)n) : 0;
        uint64_t t99 = n ? (uint64_t)ceil(0.99 * (double)n) : 0;
        if (t95 < 1 && n) t95 = 1;
        if (t99 < 1 && n) t99 = 1;
        for (int i = 0; i < 65; ++i) {
            acc += g_hist[i];
            if (!p95 && n && acc >= t95) p95 = (uint64_t)i;
            if (!p99 && n && acc >= t99) p99 = (uint64_t)i;
        }
        long long dtot = (long long)tot_cells_b - (long long)tot_cells_a;
        double elim = tot_cells_a
                          ? 100.0 * (double)tot_saved / (double)tot_cells_a
                          : 0.0;
        double elim2 = tot_cells_a
                           ? 100.0 * (double)(tot_cells_a > tot_cells_b
                                                  ? tot_cells_a - tot_cells_b
                                                  : 0) /
                                 (double)tot_cells_a
                           : 0.0;
        printf("\nEFFICACY total cells %llu->%llu (%+lld) | skips %llu "
               "saved %llu pool %llu hits %llu\n",
               (unsigned long long)tot_cells_a,
               (unsigned long long)tot_cells_b, dtot,
               (unsigned long long)tot_skips, (unsigned long long)tot_saved,
               (unsigned long long)tot_pool, (unsigned long long)tot_hits);
        printf("EFFICACY skip len: n=%llu avg=%.2f p95=%llu p99=%llu "
               "max=%u\n",
               (unsigned long long)n, avg, (unsigned long long)p95,
               (unsigned long long)p99, g_len_max);
        printf("EFFICACY walk eliminado: saved/cells_a=%.2f%% "
               "(cells diff=%.2f%%)\n",
               elim, elim2);
        /* Resposta exigida: quanto dos 81.8%% desaparece? saved e air. */
        FILE *ef = fopen("build/column_range_efficacy.csv", "w");
        if (ef) {
            fprintf(ef, "cells_a,cells_b,dcells,skips,saved,pool,hits,avg_"
                        "len,p95,p99,max_len,elim_saved_pct,elim_diff_pct\n");
            fprintf(ef, "%llu,%llu,%lld,%llu,%llu,%llu,%llu,%.3f,%llu,%llu,"
                        "%u,%.3f,%.3f\n",
                    (unsigned long long)tot_cells_a,
                    (unsigned long long)tot_cells_b, dtot,
                    (unsigned long long)tot_skips,
                    (unsigned long long)tot_saved,
                    (unsigned long long)tot_pool,
                    (unsigned long long)tot_hits, avg,
                    (unsigned long long)p95, (unsigned long long)p99,
                    g_len_max, elim, elim2);
            fclose(ef);
        }
    }

    /* Teste edit: render->break->render->place->render. */
    {
        printf("\nEDIT test: render->break->render->place->render\n");
        if (!preview_setup_scene(&game, "flat")) {
            fprintf(stderr, "FAIL edit: flat scene missing\n");
            failed = 1;
        } else {
            recenter(&game);
            /* Acha (x,z) residente com banda valida e espaco acima. */
            int ox, oz;
            world_window_origin(game.world, &ox, &oz);
            int found = 0, ex = 0, ez = 0, emax = 0, emin = 0;
            WorldColumnView vv;
            for (int dz = 0; dz < 5 && !found; ++dz) {
                for (int dx = 0; dx < 5 && !found; ++dx) {
                    if (world_resolve_column(game.world, ox + dx, oz + dz,
                                             &vv) != WORLD_ACCESS_OK)
                        continue;
                    for (int lz = 0; lz < 16 && !found; ++lz) {
                        for (int lx = 0; lx < 16 && !found; ++lx) {
                            int idx = lz * 16 + lx;
                            int mn = (int)vv.col_min[idx];
                            int mx = (int)vv.col_max[idx];
                            if (mn <= mx && mx + 4 < WORLD_HEIGHT) {
                                ex = (ox + dx) * 16 + lx;
                                ez = (oz + dz) * 16 + lz;
                                emin = mn;
                                emax = mx;
                                found = 1;
                            }
                        }
                    }
                }
            }
            if (!found) {
                fprintf(stderr, "FAIL edit: no banded column found\n");
                failed = 1;
            } else {
                /* Baseline: A vs B identicos antes do edit. */
                voxel_renderer_set_column_range_skip(0);
                voxel_renderer_reset_lod_stats();
                voxel_renderer_set_lod_stats(0);
                voxel_renderer_draw(&fb, &game);
                memcpy(fa, fb.pixels, count * sizeof(uint32_t));
                voxel_renderer_set_column_range_skip(1);
                voxel_renderer_draw(&fb, &game);
                memcpy(fbb, fb.pixels, count * sizeof(uint32_t));
                voxel_renderer_set_column_range_skip(0);
                size_t d0 = 0;
                for (size_t i = 0; i < count; ++i)
                    if (fa[i] != fbb[i]) ++d0;
                printf("edit baseline %d,%d band [%d,%d]: pxdiff %llu\n",
                       ex, ez, emin, emax, (unsigned long long)d0);
                if (d0) failed = 1;
                /* Break: remove o topo (vira ar). Stale superset OK. */
                int ytop = emax;
                uint8_t had = 0;
                (void)world_get_block(game.world, ex, ytop, ez, &had);
                (void)world_set_block(game.world, ex, ytop, ez, 0);
                /* Verifica: nenhum ocupado fora do intervalo (stale cobre). */
                if (world_resolve_column(game.world, ex >> 4, ez >> 4, &vv) ==
                    WORLD_ACCESS_OK) {
                    int idx = (ez & 15) * 16 + (ex & 15);
                    int mn = (int)vv.col_min[idx];
                    int mx = (int)vv.col_max[idx];
                    for (int y = 0; y < WORLD_HEIGHT; ++y) {
                        uint8_t id = 0;
                        if (world_get_block(game.world, ex, y, ez, &id) !=
                            WORLD_ACCESS_OK)
                            continue;
                        if (id != 0 && (y < mn || y > mx)) {
                            fprintf(stderr,
                                    "FAIL edit break: ocupado y=%d fora "
                                    "[%d,%d]\n",
                                    y, mn, mx);
                            failed = 1;
                        }
                    }
                }
                voxel_renderer_set_column_range_skip(0);
                voxel_renderer_draw(&fb, &game);
                memcpy(fa, fb.pixels, count * sizeof(uint32_t));
                voxel_renderer_set_column_range_skip(1);
                voxel_renderer_draw(&fb, &game);
                memcpy(fbb, fb.pixels, count * sizeof(uint32_t));
                voxel_renderer_set_column_range_skip(0);
                size_t d1 = 0;
                for (size_t i = 0; i < count; ++i)
                    if (fa[i] != fbb[i]) ++d1;
                printf("edit after break y=%d: pxdiff %llu %s\n", ytop,
                       (unsigned long long)d1,
                       d1 == 0 ? "identical" : "DIFFERS");
                if (d1) failed = 1;
                /* Place: ocupado FORA do intervalo antigo deve expandir.
                   Escolhe y=emax+3 (acima, ainda <128). */
                int yplace = emax + 3;
                if (yplace >= WORLD_HEIGHT) yplace = emin - 2;
                (void)world_set_block(game.world, ex, yplace, ez, 4);
                if (world_resolve_column(game.world, ex >> 4, ez >> 4, &vv) ==
                    WORLD_ACCESS_OK) {
                    int idx = (ez & 15) * 16 + (ex & 15);
                    int mn = (int)vv.col_min[idx];
                    int mx = (int)vv.col_max[idx];
                    if (yplace < mn || yplace > mx) {
                        fprintf(stderr,
                                "FAIL edit place: y=%d fora [%d,%d] apos "
                                "expand\n",
                                yplace, mn, mx);
                        failed = 1;
                    }
                    /* Exaustivo: nenhum ocupado fora. */
                    for (int y = 0; y < WORLD_HEIGHT; ++y) {
                        uint8_t id = 0;
                        if (world_get_block(game.world, ex, y, ez, &id) !=
                            WORLD_ACCESS_OK)
                            continue;
                        if (id != 0 && (y < mn || y > mx)) {
                            fprintf(stderr,
                                    "FAIL edit place: ocupado y=%d fora "
                                    "[%d,%d]\n",
                                    y, mn, mx);
                            failed = 1;
                        }
                    }
                }
                voxel_renderer_set_column_range_skip(0);
                voxel_renderer_draw(&fb, &game);
                memcpy(fa, fb.pixels, count * sizeof(uint32_t));
                voxel_renderer_set_column_range_skip(1);
                voxel_renderer_draw(&fb, &game);
                memcpy(fbb, fb.pixels, count * sizeof(uint32_t));
                voxel_renderer_set_column_range_skip(0);
                size_t d2 = 0;
                for (size_t i = 0; i < count; ++i)
                    if (fa[i] != fbb[i]) ++d2;
                printf("edit after place y=%d: pxdiff %llu %s\n", yplace,
                       (unsigned long long)d2,
                       d2 == 0 ? "identical" : "DIFFERS");
                if (d2) failed = 1;
                /* Restaura janela (re-stream deriva exato). */
                recenter(&game);
            }
        }
    }

    /* Custo A/B intercalado + multi-seed + metadado. */
    {
        printf("\nCOST interleaved A/B + multi-seed + metadata\n");
        static const uint32_t seeds[] = {0x51ed2701u, 0x12345678u,
                                         0xdeadbeefu};
        static const char *cost_scenes[] = {"flat", "high", "sky"};
        FILE *cf = fopen("build/column_range_cost.csv", "w");
        if (cf) {
            fprintf(cf, "seed,scene,arm,rep,ms\n");
        }
        for (size_t sdi = 0; sdi < sizeof(seeds) / sizeof(seeds[0]);
             ++sdi) {
            game_free(&game);
            memset(&game, 0, sizeof(game));
            if (!game_init(&game, seeds[sdi])) {
                fprintf(stderr, "FAIL cost seed init\n");
                failed = 1;
                break;
            }
            game.day_phase = DAY_PHASE;
            game.settings.render_dist = 2;
            voxel_renderer_set_size(res, res);
            fb.width = voxel_renderer_width();
            fb.height = voxel_renderer_height();
            shipping_config();
            for (size_t ci = 0;
                 ci < sizeof(cost_scenes) / sizeof(cost_scenes[0]); ++ci) {
                const char *sc = cost_scenes[ci];
                if (!preview_setup_scene(&game, sc)) continue;
                recenter(&game);
                /* Metadado: tempo de derivacao full-scan (25 colunas). */
                {
                    int ox, oz;
                    world_window_origin(game.world, &ox, &oz);
                    /* Derivacao ja ocorreu no stream; aqui mede re-scan
                       puro sobre as 25 colunas (pior caso). */
                    uint64_t t0 = now_ns();
                    for (int dz = 0; dz < 5; ++dz) {
                        for (int dx = 0; dx < 5; ++dx) {
                            WorldColumnView v;
                            if (world_resolve_column(game.world, ox + dx,
                                                     oz + dz, &v) !=
                                WORLD_ACCESS_OK)
                                continue;
                            volatile uint64_t acc = 0;
                            for (int y = 0; y < WORLD_HEIGHT; ++y) {
                                size_t base =
                                    (size_t)(y >> 4) * 4096u +
                                    (size_t)(y & 15) * 256u;
                                for (int lz = 0; lz < 16; ++lz)
                                    for (int lx = 0; lx < 16; ++lx)
                                        acc += v.blocks[base +
                                                        (size_t)lz * 16u +
                                                        (size_t)lx] !=
                                               0;
                            }
                            (void)acc;
                        }
                    }
                    uint64_t t1 = now_ns();
                    printf("cost meta seed 0x%08x %s scan25=%.3f ms\n",
                           seeds[sdi], sc, (double)(t1 - t0) / 1e6);
                }
                /* A/B intercalado: 20 reps, ordem alternada por rep. */
                const int REPS = 20;
                uint64_t ta[20], tb[20];
                for (int r = 0; r < REPS; ++r) {
                    int order = r & 1; /* 0: A,B  1: B,A */
                    if (order == 0) {
                        voxel_renderer_set_column_range_skip(0);
                        uint64_t t0 = now_ns();
                        voxel_renderer_draw(&fb, &game);
                        uint64_t t1 = now_ns();
                        ta[r] = t1 - t0;
                        if (cf)
                            fprintf(cf, "0x%08x,%s,A,%d,%.4f\n",
                                    seeds[sdi], sc, r,
                                    (double)ta[r] / 1e6);
                        voxel_renderer_set_column_range_skip(1);
                        t0 = now_ns();
                        voxel_renderer_draw(&fb, &game);
                        t1 = now_ns();
                        tb[r] = t1 - t0;
                        if (cf)
                            fprintf(cf, "0x%08x,%s,B,%d,%.4f\n",
                                    seeds[sdi], sc, r,
                                    (double)tb[r] / 1e6);
                    } else {
                        voxel_renderer_set_column_range_skip(1);
                        uint64_t t0 = now_ns();
                        voxel_renderer_draw(&fb, &game);
                        uint64_t t1 = now_ns();
                        tb[r] = t1 - t0;
                        if (cf)
                            fprintf(cf, "0x%08x,%s,B,%d,%.4f\n",
                                    seeds[sdi], sc, r,
                                    (double)tb[r] / 1e6);
                        voxel_renderer_set_column_range_skip(0);
                        t0 = now_ns();
                        voxel_renderer_draw(&fb, &game);
                        t1 = now_ns();
                        ta[r] = t1 - t0;
                        if (cf)
                            fprintf(cf, "0x%08x,%s,A,%d,%.4f\n",
                                    seeds[sdi], sc, r,
                                    (double)ta[r] / 1e6);
                    }
                }
                voxel_renderer_set_column_range_skip(0);
                uint64_t sa_[20], sb_[20];
                memcpy(sa_, ta, sizeof(ta));
                memcpy(sb_, tb, sizeof(tb));
                uint64_t meda = median_u64(sa_, REPS);
                uint64_t medb = median_u64(sb_, REPS);
                memcpy(sa_, ta, sizeof(ta));
                memcpy(sb_, tb, sizeof(tb));
                uint64_t p95a = pct_u64(sa_, REPS, 0.95);
                uint64_t p95b = pct_u64(sb_, REPS, 0.95);
                memcpy(sa_, ta, sizeof(ta));
                memcpy(sb_, tb, sizeof(tb));
                uint64_t p99a = pct_u64(sa_, REPS, 0.99);
                uint64_t p99b = pct_u64(sb_, REPS, 0.99);
                memcpy(sa_, ta, sizeof(ta));
                memcpy(sb_, tb, sizeof(tb));
                qsort(sa_, REPS, sizeof(uint64_t), cmp_u64);
                qsort(sb_, REPS, sizeof(uint64_t), cmp_u64);
                uint64_t maxa = sa_[REPS - 1], maxb = sb_[REPS - 1];
                double dmed = meda ? 100.0 * ((double)medb - (double)meda) /
                                         (double)meda
                                   : 0.0;
                printf("cost 0x%08x %-5s A med %.3f p95 %.3f p99 %.3f max "
                       "%.3f ms | B med %.3f p95 %.3f p99 %.3f max %.3f ms "
                       "| dmed %+.2f%%\n",
                       seeds[sdi], sc, (double)meda / 1e6,
                       (double)p95a / 1e6, (double)p99a / 1e6,
                       (double)maxa / 1e6, (double)medb / 1e6,
                       (double)p95b / 1e6, (double)p99b / 1e6,
                       (double)maxb / 1e6, dmed);
            }
        }
        if (cf) fclose(cf);
    }

    free(fa);
    free(fbb);
    free(fb.pixels);
    game_free(&game);
    voxel_renderer_shutdown();
    if (failed) {
        fputs("column_range_gate FAILED\n", stderr);
        return 1;
    }
    puts("column_range_gate passed");
    return 0;
}
