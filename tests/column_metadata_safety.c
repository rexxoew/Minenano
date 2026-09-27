/* FASE column skip — F2: what a per-(x,z) vertical band can and cannot prove.
 *
 * The candidate metadata is a pair of bytes per (x,z) cell: the lowest and the
 * highest occupied Y of that column. This harness establishes, by exhaustive
 * assertion over deterministic random edit sequences, exactly which claim is
 * sound and what the update policy costs:
 *
 *   SOUND     "y > max  =>  the cell is air"   (and "y < min => air")
 *             A certificate of emptiness OUTSIDE the band. It survives caves,
 *             overhangs and floating blocks, because the band only has to be a
 *             SUPERSET of the occupied set, not an exact description of it.
 *
 *   UNSOUND   "y <= max =>  the cell is occupied"
 *             A column with a cave has air between its floor and its ceiling,
 *             so the band interior says nothing. A mechanism that read the
 *             band as an occupancy map would stop the ray in mid-air.
 *
 * Two update policies are compared. The project's never-shrink policy (which
 * world_set_block already applies to the per-section min/max) is sound by
 * construction — the band can only grow, so it can only ever be a bigger
 * superset. Its cost is measured: a band that never shrinks decays towards the
 * whole world after a column is mined, and a band that wide proves nothing.
 *
 * Pure logic, no world state, no renderer: host only. */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define WORLD_HEIGHT 128

typedef struct {
    uint8_t occ[WORLD_HEIGHT];
    int lo, hi; /* the maintained band */
} Column;

/* Deterministic LCG: the sequence must be the same on every machine, because
   the counts below are the evidence. */
static uint32_t rng_state = 0x51ed2701u;
static uint32_t rng(void) {
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state >> 8;
}

static void true_band(const Column *c, int *lo, int *hi) {
    *lo = WORLD_HEIGHT;
    *hi = -1;
    for (int y = 0; y < WORLD_HEIGHT; ++y)
        if (c->occ[y]) {
            if (y < *lo) *lo = y;
            *hi = y;
        }
}

/* The project's policy, as world_set_block already implements it for the
   per-section min/max: a non-air write expands the band; a removal does not
   touch it. */
static void place_conservative(Column *c, int y) {
    c->occ[y] = 1;
    if (y < c->lo) c->lo = y;
    if (y > c->hi) c->hi = y;
}
static void remove_conservative(Column *c, int y) { c->occ[y] = 0; }

/* Shrinking is allowed, but only when the new bound still covers everything
   that is still occupied. Removing the extreme cell and stepping one past it
   satisfies that without a scan. */
static void remove_step_back(Column *c, int y) {
    c->occ[y] = 0;
    if (y == c->hi && c->hi > 0) c->hi = y - 1;
    if (y == c->lo && c->lo < WORLD_HEIGHT - 1) c->lo = y + 1;
}

/* A shrink that is NOT backed by a check of the remaining occupied set: it
   steps two cells past the removed one on the assumption that the cell below
   is occupied. That assumption is exactly what a cave violates. */
static void remove_unchecked(Column *c, int y) {
    c->occ[y] = 0;
    if (y == c->hi) c->hi = y - 2;
    if (y == c->lo) c->lo = y + 2;
}

/* The sound certificate: nothing occupied outside [lo,hi]. */
static int certificate_violations(const Column *c) {
    int bad = 0;
    for (int y = 0; y < WORLD_HEIGHT; ++y) {
        if (!c->occ[y]) continue;
        if (y > c->hi || y < c->lo) ++bad;
    }
    return bad;
}

int main(void) {
    int failures = 0;

    /* --- 1. The conservative policy never breaks the certificate ---------- */
    {
        Column c;
        memset(&c, 0, sizeof c);
        c.lo = WORLD_HEIGHT;
        c.hi = -1;
        uint64_t places = 0, removes = 0, violations = 0;
        for (int i = 0; i < 200000; ++i) {
            const int y = (int)(rng() % WORLD_HEIGHT);
            if ((rng() & 1u) != 0u) {
                place_conservative(&c, y);
                ++places;
            } else {
                remove_conservative(&c, y);
                ++removes;
            }
            violations += (uint64_t)certificate_violations(&c);
        }
        printf("1. never-shrink policy: %llu places, %llu removes, "
               "certificate violations %llu\n",
               (unsigned long long)places, (unsigned long long)removes,
               (unsigned long long)violations);
        if (violations != 0) {
            fputs("   FAIL: the sound claim was violated\n", stderr);
            ++failures;
        }
    }

    /* --- 2. "y <= max" is NOT occupancy ----------------------------------- */
    {
        /* A real cave shape: floor, a ledge, and a ceiling, with air between. */
        Column c;
        memset(&c, 0, sizeof c);
        c.lo = WORLD_HEIGHT;
        c.hi = -1;
        place_conservative(&c, 5);  /* cave floor */
        place_conservative(&c, 30); /* ledge */
        place_conservative(&c, 60); /* ceiling, terrain above */
        int claimed = 0, really_air = 0;
        for (int y = c.lo; y <= c.hi; ++y) {
            ++claimed;
            if (!c.occ[y]) ++really_air;
        }
        printf("2. band [%d,%d] spans %d cells; %d of them are AIR "
               "(max alone would call them occupied)\n",
               c.lo, c.hi, claimed, really_air);
        if (really_air == 0) {
            fputs("   FAIL: expected the band interior to contain air\n", stderr);
            ++failures;
        }
        if (certificate_violations(&c) != 0) {
            fputs("   FAIL: certificate broken on the cave shape\n", stderr);
            ++failures;
        }
    }

    /* --- 3. A shrink must be backed by a check ---------------------------- */
    {
        Column a, b;
        memset(&a, 0, sizeof a);
        memset(&b, 0, sizeof b);
        a.lo = b.lo = WORLD_HEIGHT;
        a.hi = b.hi = -1;
        /* Occupied at 10, 70 and 71: removing the top cell must leave 70
           inside the band. */
        place_conservative(&a, 10);
        place_conservative(&a, 70);
        place_conservative(&a, 71);
        place_conservative(&b, 10);
        place_conservative(&b, 70);
        place_conservative(&b, 71);
        remove_step_back(&a, 71);
        remove_unchecked(&b, 71);
        const int va = certificate_violations(&a);
        const int vb = certificate_violations(&b);
        printf("3. remove the top of {10,70,71}: step-back -> band [%d,%d] "
               "violations %d | unchecked -> band [%d,%d] violations %d\n",
               a.lo, a.hi, va, b.lo, b.hi, vb);
        if (va != 0) {
            fputs("   FAIL: a checked shrink must stay sound\n", stderr);
            ++failures;
        }
        if (vb == 0) {
            fputs("   FAIL: expected the unchecked shrink to cut below a "
                  "block\n", stderr);
            ++failures;
        }
    }

    /* --- 4. What never shrinking costs in precision ----------------------- */
    {
        Column c;
        memset(&c, 0, sizeof c);
        c.lo = WORLD_HEIGHT;
        c.hi = -1;
        /* A realistic cycle: raise a pillar, then mine it back down. */
        uint64_t maintained_sum = 0, true_sum = 0;
        int samples = 0;
        for (int cycle = 0; cycle < 2000; ++cycle) {
            const int top = 40 + (int)(rng() % 60);
            for (int y = 1; y <= top; ++y) place_conservative(&c, y);
            for (int y = top; y >= 1; --y) remove_conservative(&c, y);
            int tlo, thi;
            true_band(&c, &tlo, &thi);
            const int maintained = c.hi - c.lo + 1;
            const int truth = thi < tlo ? 0 : thi - tlo + 1;
            maintained_sum += (uint64_t)maintained;
            true_sum += (uint64_t)truth;
            ++samples;
        }
        printf("4. precision cost of never shrinking: maintained band %.1f "
               "cells vs true %.1f cells over %d build/mine cycles\n",
               (double)maintained_sum / samples, (double)true_sum / samples,
               samples);
    }

    printf("\nF2 verdict: %s\n",
           failures == 0
               ? "band is SOUND as an emptiness certificate OUTSIDE the band, "
                 "UNSOUND as an occupancy map; shrinking is sound only when "
                 "checked, and never shrinking decays"
               : "FAILED");
    return failures == 0 ? 0 : 1;
}
