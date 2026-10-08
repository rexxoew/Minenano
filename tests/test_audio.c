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

    /* Enabling is idempotent and best-effort: with no /dev/dsp the driver
       stays silent instead of failing. */
    minenano_audio_set_enabled(1);
    minenano_audio_set_enabled(1);
    const int available = minenano_audio_available();
    CHECK(available == 0 || available == 1);

    for (int sound = 0; sound < MINENANO_SOUND_COUNT; ++sound) {
        for (int i = 0; i < 500; ++i) minenano_audio_event(sound);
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
