#include "audio.h"
#include "game.h"

#include <stdio.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "audio check failed at %s:%d: %s\n", \
                __FILE__, __LINE__, #condition); \
        return 1; \
    } \
} while (0)

int main(void) {
    /* The vocabulary is pinned: breakout, place, step, hurt, craft, pickup
       (6) + 4 break + 4 step material variants (8) + explode, shoot,
       mob-hurt (3) + splash, portal, fuse (3) + ten mob voices (10) +
       eat, drink, chest, door (4) = 34. A new event without a buffer is a
       crash, so the count failing here means the tables above drifted. */
    CHECK(MINENANO_SOUND_COUNT == 34);
    CHECK(MINENANO_SOUND_PIG == 20);
    CHECK(MINENANO_SOUND_SLIME == 29);
    CHECK(MINENANO_SOUND_EAT == 30);
    CHECK(MINENANO_SOUND_DRINK == 31);
    CHECK(MINENANO_SOUND_CHEST == 32);
    CHECK(MINENANO_SOUND_DOOR == 33);
    CHECK(MINENANO_SOUND_SPLASH == 17);
    CHECK(MINENANO_SOUND_PORTAL == 18);
    CHECK(MINENANO_SOUND_FUSE == 19);
#ifdef MINENANO_TESTING
    /* 16 kHz budget: every duration derives from the rate, so the lengths
       are pinned as rate fractions, not magic numbers. */
    CHECK(minenano_audio_test_rate() == 16000);
    const int rate = minenano_audio_test_rate();
    CHECK(minenano_audio_test_len(MINENANO_SOUND_BREAK) == rate / 10);
    CHECK(minenano_audio_test_len(MINENANO_SOUND_PLACE) == rate * 3 / 50);
    CHECK(minenano_audio_test_len(MINENANO_SOUND_STEP) == rate / 20);
    CHECK(minenano_audio_test_len(MINENANO_SOUND_HURT) == rate * 13 / 100);
    CHECK(minenano_audio_test_len(MINENANO_SOUND_CRAFT) ==
          rate * 7 / 100 + rate * 9 / 100);
    CHECK(minenano_audio_test_len(MINENANO_SOUND_PICKUP) == rate * 6 / 100);
    CHECK(minenano_audio_test_len(MINENANO_SOUND_EXPLODE) == rate * 4 / 10);
    CHECK(minenano_audio_test_len(MINENANO_SOUND_SHOOT) == rate / 20);
    CHECK(minenano_audio_test_len(MINENANO_SOUND_MOB_HURT) == rate * 12 / 100);
    CHECK(minenano_audio_test_len(MINENANO_SOUND_SPLASH) == rate / 4);
    CHECK(minenano_audio_test_len(MINENANO_SOUND_PORTAL) == rate * 45 / 100);
    CHECK(minenano_audio_test_len(MINENANO_SOUND_FUSE) == rate / 2);
    CHECK(minenano_audio_test_len(MINENANO_SOUND_PIG) == rate * 24 / 100);
    CHECK(minenano_audio_test_len(MINENANO_SOUND_COW) == rate * 60 / 100);
    CHECK(minenano_audio_test_len(MINENANO_SOUND_SHEEP) == rate * 45 / 100);
    CHECK(minenano_audio_test_len(MINENANO_SOUND_CHICKEN) == rate * 20 / 100);
    CHECK(minenano_audio_test_len(MINENANO_SOUND_ZOMBIE) == rate * 60 / 100);
    CHECK(minenano_audio_test_len(MINENANO_SOUND_SKELETON) == rate * 22 / 100);
    CHECK(minenano_audio_test_len(MINENANO_SOUND_SPIDER) == rate * 28 / 100);
    CHECK(minenano_audio_test_len(MINENANO_SOUND_GHAST) == rate * 60 / 100);
    CHECK(minenano_audio_test_len(MINENANO_SOUND_PIGMAN) == rate * 30 / 100);
    CHECK(minenano_audio_test_len(MINENANO_SOUND_SLIME) == rate * 12 / 100);
    CHECK(minenano_audio_test_len(MINENANO_SOUND_EAT) == rate * 22 / 100);
    CHECK(minenano_audio_test_len(MINENANO_SOUND_DRINK) == rate * 30 / 100);
    CHECK(minenano_audio_test_len(MINENANO_SOUND_CHEST) == rate * 26 / 100);
    CHECK(minenano_audio_test_len(MINENANO_SOUND_DOOR) == rate * 34 / 100);
    CHECK(minenano_audio_test_len(-1) == -1);
    CHECK(minenano_audio_test_len(MINENANO_SOUND_COUNT) == -1);
    CHECK(minenano_audio_test_data(-1) == 0);
    CHECK(minenano_audio_test_data(MINENANO_SOUND_COUNT) == 0);
    /* The bakes are deterministic (fixed phase, fixed noise seed): fill
       twice and every byte must match. */
    minenano_audio_test_fill();
    unsigned first_sum = 0;
    for (int sound = 0; sound < MINENANO_SOUND_COUNT; ++sound) {
        const int n = minenano_audio_test_len(sound);
        const unsigned char *data = minenano_audio_test_data(sound);
        CHECK(n > 0);
        CHECK(data != 0);
        for (int i = 0; i < n; ++i) first_sum = first_sum * 31u + data[i];
    }
    minenano_audio_test_fill();
    unsigned second_sum = 0;
    for (int sound = 0; sound < MINENANO_SOUND_COUNT; ++sound) {
        const int n = minenano_audio_test_len(sound);
        const unsigned char *data = minenano_audio_test_data(sound);
        for (int i = 0; i < n; ++i) second_sum = second_sum * 31u + data[i];
    }
    CHECK(first_sum == second_sum);
    /* Every voice is click-free (edges at exactly 128), never clips, and
       never bakes silence. */
    for (int sound = 0; sound < MINENANO_SOUND_COUNT; ++sound) {
        const int n = minenano_audio_test_len(sound);
        const unsigned char *data = minenano_audio_test_data(sound);
        CHECK(data[0] == 128);
        CHECK(data[n - 1] == 128);
        int loud = 0;
        for (int i = 0; i < n; ++i) {
            CHECK(data[i] >= 1 && data[i] <= 254);
            const int dev = (int)data[i] - 128;
            if (dev < -6 || dev > 6) ++loud;
        }
        CHECK(loud * 20 >= n);
    }
    /* The mixer: one full-volume voice reproduces its bake exactly, two
       voices sum, half volume halves, a finished voice frees its slot, and
       a pile-up never leaves the signed 8-bit range. */
    {
        static int levels[16000];
        const int n = minenano_audio_test_len(MINENANO_SOUND_BREAK);
        const unsigned char *bake = minenano_audio_test_data(MINENANO_SOUND_BREAK);
        CHECK(minenano_audio_test_mix(levels, 64) == 0);
        for (int i = 0; i < 64; ++i) CHECK(levels[i] == 0);
        minenano_audio_test_start(MINENANO_SOUND_BREAK, 255u);
        CHECK(minenano_audio_test_mix(levels, n) == 1);
        int exact = 1;
        for (int i = 0; i < n; ++i) {
            int want = (int)bake[i] - 128;
            const int mag = want < 0 ? -want : want;
            if (mag > 96) {
                int knee = 96 + (mag - 96) / 3;
                want = want < 0 ? -knee : knee;
            }
            if (levels[i] != want) exact = 0;
        }
        CHECK(exact);
        CHECK(minenano_audio_test_mix(levels, 16) == 0);   /* freed */
        minenano_audio_test_start(MINENANO_SOUND_BREAK, 128u);
        (void)minenano_audio_test_mix(levels, n);
        int peak = 0;
        for (int i = 0; i < n; ++i) {
            const int m = levels[i] < 0 ? -levels[i] : levels[i];
            if (m > peak) peak = m;
        }
        CHECK(peak > 0 && peak <= 61);
        minenano_audio_test_start(MINENANO_SOUND_STEP, 255u);
        minenano_audio_test_start(MINENANO_SOUND_PLACE, 255u);
        CHECK(minenano_audio_test_mix(levels, 8) == 2);
        (void)minenano_audio_test_mix(levels, 16000);
        CHECK(minenano_audio_test_mix(levels, 8) == 0);
        /* More events than voices: the pool steals, never overflows. */
        for (int i = 0; i < minenano_audio_test_voice_limit() * 3; ++i)
            minenano_audio_test_start(MINENANO_SOUND_EXPLODE, 255u);
        CHECK(minenano_audio_test_mix(levels, 4000) ==
              minenano_audio_test_voice_limit());
        for (int i = 0; i < 4000; ++i)
            CHECK(levels[i] >= -127 && levels[i] <= 127);
        (void)minenano_audio_test_mix(levels, 16000);
        minenano_audio_test_start(MINENANO_SOUND_BREAK, 0u);   /* silence */
        minenano_audio_test_start(-1, 255u);
        minenano_audio_test_start(MINENANO_SOUND_COUNT, 255u);
        CHECK(minenano_audio_test_mix(levels, 8) == 0);
    }
#else
    /* Without MINENANO_TESTING the fill inspection does not exist; the
       contract checks below still run. */
#endif
    /* Silent by default: init alone must never open the device. */
    minenano_audio_init();
    minenano_audio_init();
    CHECK(minenano_audio_available() == 0);

    /* Events into a silent driver are safe no-ops. */
    for (int sound = 0; sound < MINENANO_SOUND_COUNT; ++sound) {
        for (int i = 0; i < 500; ++i) minenano_audio_event(sound);
    }
    minenano_audio_event(-1);
    minenano_audio_event(MINENANO_SOUND_COUNT);
    minenano_audio_event(999);

    /* Volume-scaled events obey the same contract: full, halved, muted,
       and out of range, all silent without a device. */
    for (int sound = 0; sound < MINENANO_SOUND_COUNT; ++sound) {
        minenano_audio_event_vol(sound, 255u);
        minenano_audio_event_vol(sound, 128u);
        minenano_audio_event_vol(sound, 0u);
    }
    minenano_audio_event_vol(-1, 255u);
    minenano_audio_event_vol(MINENANO_SOUND_COUNT, 255u);
    minenano_audio_event_vol(999, 100u);

    /* Enabling is idempotent and best-effort: with no /dev/dsp the driver
       stays silent instead of failing. */
    minenano_audio_set_enabled(1);
    minenano_audio_set_enabled(1);
    const int available = minenano_audio_available();
    CHECK(available == 0 || available == 1);

    for (int sound = 0; sound < MINENANO_SOUND_COUNT; ++sound) {
        for (int i = 0; i < 500; ++i) minenano_audio_event(sound);
        minenano_audio_event_vol(sound, 255u);
        minenano_audio_event_vol(sound, 0u);
    }
    minenano_audio_event(-1);
    minenano_audio_event(MINENANO_SOUND_COUNT);
    minenano_audio_event(999);

    /* Disabling closes (or keeps closed) and is idempotent too. */
    minenano_audio_set_enabled(0);
    minenano_audio_set_enabled(0);
    CHECK(minenano_audio_available() == 0);

    minenano_audio_shutdown();
    minenano_audio_shutdown();
    CHECK(minenano_audio_available() == 0);

    minenano_audio_event(MINENANO_SOUND_BREAK);
    minenano_audio_event(-1);
    minenano_audio_event(999);

    puts("all audio checks passed");
    return 0;
}
