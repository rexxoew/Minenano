#ifndef MINENANO_RG_NANO_AUDIO_H
#define MINENANO_RG_NANO_AUDIO_H

/* Sound ids are the MINENANO_SOUND_* enum in game.h (gameplay vocabulary,
   shared so the game, the driver and the tests cannot drift). The driver
   treats the value as an opaque index and ignores anything out of range.
 *
 * Policy: silent by default. minenano_audio_init() never opens the device;
 * sound starts only after minenano_audio_set_enabled(1) (wired to the
 * SOUND settings toggle by main.c), and stops on set_enabled(0) or
 * shutdown. A silent driver is preferable to the old always-on square-wave
 * beeper, which fired on hardware with no mixer to tame it.
 *
 * Sample budget (when enabled): mono 8-bit unsigned PCM at 8 kHz, one
 * static buffer per event (100-1040 samples each, ~4 KiB total, all
 * .bss). Writes are best-effort nonblocking to /dev/dsp; no mixing, no
 * threads, no heap, no decoders. Real instrument samples would replace the
 * synthesized fills in place: the event table, the budget and the call
 * sites stay the same, which is why the fills live behind audio_fill_tone
 * instead of inline in init. */

void minenano_audio_init(void);
void minenano_audio_shutdown(void);
/* Idempotent: opening twice or closing twice is a no-op. */
void minenano_audio_set_enabled(int enabled);
void minenano_audio_event(int sound);
int minenano_audio_available(void);

#endif
