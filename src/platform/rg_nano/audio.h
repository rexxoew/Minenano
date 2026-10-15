#ifndef MINENANO_RG_NANO_AUDIO_H
#define MINENANO_RG_NANO_AUDIO_H

/* Sound ids are the MINENANO_SOUND_* enum in game.h (gameplay vocabulary,
   shared so the game, the driver and the tests cannot drift). The driver
   treats the value as an opaque index and ignores anything out of range.
 *
 * Policy: minenano_audio_init() never opens the device; sound starts only
 * after minenano_audio_set_enabled(1) (wired to the SOUND setting by
 * main.c, on by default) and stops on set_enabled(0) or shutdown.
 *
 * Sample budget (when enabled): mono 8-bit unsigned PCM at 16 kHz, one
 * static buffer per event (800-8000 samples each, ~46 KiB total, all
 * .bss). The device is configured through the OSS ioctls (format, channels,
 * rate; whatever it answers is honoured by a 16.16 resampling step). Events
 * start voices in an 8-voice mixer and minenano_audio_pump(), once per
 * frame, keeps ~100 ms of mix queued in the nonblocking /dev/dsp. No
 * threads, no heap, no decoders. The fills are harmonic tones (fundamental
 * plus 2nd/3rd partials, frequency glide, decay envelope) and fixed-seed
 * filtered noise, baked once at open: the event table, the budget and the
 * call sites stay the same, which is why the fills live behind
 * audio_fill_voice/audio_fill_noise instead of inline in init. */

void minenano_audio_init(void);
void minenano_audio_shutdown(void);
/* Idempotent: opening twice or closing twice is a no-op. */
void minenano_audio_set_enabled(int enabled);
void minenano_audio_event(int sound);
/* Same event at reduced volume (0-255, 255 = full): the distance model.
   Out-of-range sounds are ignored like above; vol 0 is silence. */
void minenano_audio_event_vol(int sound, unsigned vol);
/* Once per frame from the main loop: tops up the device queue with the
   live mix. A no-op while disabled or on a device that cannot report its
   queue (that fallback writes each event when raised). */
void minenano_audio_pump(void);
int minenano_audio_available(void);

#ifdef MINENANO_TESTING
/* Host-only inspection of the baked voices (lengths, bytes). The fills are
   shared across platforms so the suite verifies them on any target;
   shipping builds never see these symbols. */
int minenano_audio_test_rate(void);
void minenano_audio_test_fill(void);
int minenano_audio_test_len(int sound);
const unsigned char *minenano_audio_test_data(int sound);
/* The mixer, deviceless: start a voice, then pull n signed levels. */
void minenano_audio_test_start(int sound, unsigned vol);
int minenano_audio_test_mix(int *levels, int n);
int minenano_audio_test_voice_limit(void);
#endif

#endif
