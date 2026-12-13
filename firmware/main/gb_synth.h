/* The Game Boy (DMG) sound engine: two pulses, a wave channel and noise,
 * played over MIDI with the same channel layout and controls as the NES
 * engine (nes_synth.h), plus the Game Boy's own: wave shapes, pitch sweep
 * and left/right panning.
 *
 * Two sides, each to be used from one task only, as for the NES engine:
 *   control: gb_midi, gb_knob, gb_all_notes_off (the MIDI task)
 *   audio:   gb_render (the audio task)
 * Plain C++ with no ESP-IDF dependency. */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "nes_synth.h" /* synth_src_t, SYNTH_KNOB_*, SYNTH_SAMPLE_RATE */

#ifdef __cplusplus
extern "C" {
#endif

/* Power-on settings. Call before the audio task starts. duo_mode as for
 * the NES engine: channel 1 plays both pulses. */
void gb_init(bool duo_mode);

/* One message piece, as synth_midi takes it, on channels 1-4 (0-3). */
void gb_midi(synth_src_t src, const uint8_t *bytes, int len);

/* Forgets a SysEx partway in from src. */
void gb_midi_reset(synth_src_t src);

/* A knob has moved: value 0..4095. */
void gb_knob(int knob, int value);

/* Releases every voice. */
void gb_all_notes_off(void);

/* The next stereo sample, each side -1..1 before clipping. */
void gb_render(float *left, float *right);

#ifdef __cplusplus
}
#endif
