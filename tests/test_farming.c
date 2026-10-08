/* Host-side checks for the pure farming module.
 *
 * Usage: build\tests\test_farming.exe
 * Exit code 0 when every check passes, 1 otherwise.
 */

#include "farming.h"
#include "game.h"

#include <stdio.h>

static int failures;
static int checks;

#define CHECK(condition, label)                                            \
    do {                                                                   \
        ++checks;                                                          \
        if (!(condition)) {                                                \
            fprintf(stderr, "FAIL line %d: %s\n", __LINE__, (label));      \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

static void check_till_rules(void) {
    CHECK(farm_can_till(BLOCK_GRASS) == 1, "grass can be tilled");
    CHECK(farm_can_till(BLOCK_DIRT) == 1, "dirt can be tilled");
    CHECK(farm_can_till(BLOCK_STONE) == 0, "stone cannot be tilled");
    CHECK(farm_can_till(BLOCK_SAND) == 0, "sand cannot be tilled");
    CHECK(farm_can_till(BLOCK_AIR) == 0, "air cannot be tilled");
    CHECK(farm_can_till(BLOCK_FARMLAND) == 0, "farmland cannot be re-tilled");

    CHECK(farm_till_block(BLOCK_GRASS) == (uint8_t)BLOCK_FARMLAND,
          "grass tills to farmland");
    CHECK(farm_till_block(BLOCK_DIRT) == (uint8_t)BLOCK_FARMLAND,
          "dirt tills to farmland");
    CHECK(farm_till_block(BLOCK_STONE) == (uint8_t)BLOCK_STONE,
          "stone passes through untilled");
    CHECK(farm_till_block(BLOCK_SAND) == (uint8_t)BLOCK_SAND,
          "sand passes through untilled");
}

static void check_stage_rules(void) {
    CHECK(farm_stage(0) == 0, "stage 0 stays 0");
    CHECK(farm_stage(7) == 7, "stage 7 stays 7");
    CHECK(farm_stage(8) == 0, "stage masks high bits (8 -> 0)");
    CHECK(farm_stage(0xFF) == 7, "stage masks high bits (0xFF -> 7)");

    CHECK(farm_is_mature(7) == 1, "stage 7 is mature");
    CHECK(farm_is_mature(0) == 0, "stage 0 is not mature");
    CHECK(farm_is_mature(6) == 0, "stage 6 is not mature");
    CHECK(farm_is_mature(8) == 0, "wrapped stage 8 is not mature");
}

static void check_growth_rules(void) {
    int mismatches = 0;
    int overgrown = 0;
    int grew = 0;
    uint8_t meta;
    uint32_t roll;

    for (roll = 0; roll < 1000u; ++roll) {
        if (farm_grow(3, roll) != farm_grow(3, roll)) ++mismatches;
    }
    CHECK(mismatches == 0, "same roll always yields the same growth");

    for (roll = 0; roll < 100u; ++roll) {
        if (farm_grow(0, roll) == 1) ++grew;
    }
    CHECK(grew == 35, "growth is probabilistic and advances on 35 of 100 rolls");

    for (meta = 0; meta < FARM_STAGE_COUNT; ++meta) {
        for (roll = 0; roll < 256u; ++roll) {
            uint8_t next = farm_grow(meta, roll);
            if (next >= FARM_STAGE_COUNT) ++overgrown;
            if (next < meta) ++overgrown;
        }
    }
    CHECK(overgrown == 0, "growth never exceeds stage 7 or goes backwards");

    meta = 0;
    for (roll = 0; roll < 32u; ++roll) meta = farm_grow(meta, 0);
    CHECK(meta == 7, "always-succeeding rolls mature the crop");

    CHECK(farm_grow(3, 0) == 4, "low roll advances one stage");
    CHECK(farm_grow(3, 35) == 3, "roll at the threshold does not advance");
    CHECK(farm_grow(7, 0) == 7, "mature crop stays at 7");
    CHECK(farm_grow(100, 0) == 100, "non-crop meta is returned unchanged");
    CHECK(farm_grow(255, 5) == 255, "non-crop meta survives any roll");
}

static void check_drop_rules(void) {
    uint8_t wheat = 0;
    uint8_t seeds = 0;
    uint32_t roll;
    int mature_seed_min = 99;
    int mature_seed_max = -1;
    int immature_seed_seen = 0;
    int immature_seed_absent = 0;
    int mismatches = 0;

    for (roll = 0; roll < 1000u; ++roll) {
        farm_drops(7, roll, &wheat, &seeds);
        if (wheat != 1) ++mismatches;
        if (seeds > 3) ++mismatches;
        if (seeds < mature_seed_min) mature_seed_min = seeds;
        if (seeds > mature_seed_max) mature_seed_max = seeds;

        farm_drops(0, roll, &wheat, &seeds);
        if (wheat != 0) ++mismatches;
        if (seeds > 1) ++mismatches;
        if (seeds == 1) ++immature_seed_seen;
        else ++immature_seed_absent;

        farm_drops(3, roll, &wheat, &seeds);
        if (wheat != 0) ++mismatches;
        if (seeds > 1) ++mismatches;
    }
    CHECK(mismatches == 0, "drops stay inside their ranges");
    CHECK(mature_seed_min == 0 && mature_seed_max == 3,
          "mature seeds cover 0..3 (roll % 4)");
    CHECK(immature_seed_seen > 0 && immature_seed_absent > 0,
          "immature crops sometimes drop a seed and sometimes not");

    farm_drops(7, 0, &wheat, &seeds);
    CHECK(wheat == 1 && seeds == 0, "mature roll 0: wheat 1, seeds 0");
    farm_drops(7, 7, &wheat, &seeds);
    CHECK(wheat == 1 && seeds == 3, "mature roll 7: wheat 1, seeds 3");
    farm_drops(0, 0, &wheat, &seeds);
    CHECK(wheat == 0 && seeds == 1, "immature roll 0: wheat 0, seeds 1");
    farm_drops(0, 50, &wheat, &seeds);
    CHECK(wheat == 0 && seeds == 0, "immature roll 50: wheat 0, seeds 0");

    {
        uint8_t wheat_a = 0, seeds_a = 0, wheat_b = 0, seeds_b = 0;
        farm_drops(7, 42, &wheat_a, &seeds_a);
        farm_drops(7, 42, &wheat_b, &seeds_b);
        CHECK(wheat_a == wheat_b && seeds_a == seeds_b,
              "same roll yields the same mature drops");
        farm_drops(2, 123, &wheat_a, &seeds_a);
        farm_drops(2, 123, &wheat_b, &seeds_b);
        CHECK(wheat_a == wheat_b && seeds_a == seeds_b,
              "same roll yields the same immature drops");
    }
}

int main(void) {
    check_till_rules();
    check_stage_rules();
    check_growth_rules();
    check_drop_rules();

    if (failures != 0) {
        fprintf(stderr, "%d of %d farming checks failed\n", failures, checks);
        return 1;
    }
    printf("all farming checks passed\n");
    return 0;
}
