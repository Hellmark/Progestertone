/* The sound chips together: the NES engine (nes_synth) and the Game Boy
 * engine (gb_synth), each on four MIDI channels of its own, mixed into
 * stereo. Two CCs move them, on any MIDI channel:
 *
 *   CC102 value 1-13: the NES engine plays channels value .. value+3
 *   CC103 value 1-13: the Game Boy engine, the same way
 *   value 0: that engine is off
 *
 * Engines on the same channels both play: one keyboard, two chips. Moving
 * or stopping an engine releases its notes. The same two sides as the
 * engines: control calls from the MIDI task, chips_render from the audio
 * task. Plain C++ with no ESP-IDF dependency. */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "nes_synth.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CHIPS_CC_NES_CHANNEL 102
#define CHIPS_CC_GB_CHANNEL  103
#define CHIPS_MAX_CHANNEL    13 /* the last start that leaves room for four channels */

/* Power-on settings. Call before the audio task starts. nes_channel and
 * gb_channel: first MIDI channel, 1-13, or 0 for off. */
void chips_init(bool duo_mode, uint8_t nes_channel, uint8_t gb_channel);

/* One message piece as midi_parser gives it. */
void chips_midi(synth_src_t src, const uint8_t *bytes, int len);

/* Forgets a SysEx partway in from src. */
void chips_midi_reset(synth_src_t src);

/* A knob has moved (value 0..4095): both engines follow it. */
void chips_knob(int knob, int value);

/* Releases every voice of both engines. */
void chips_all_notes_off(void);

/* Sets a CC on one MIDI channel (0-15) back to where each engine on that
 * channel starts at power-on: CC1 vibrato depth, CC7 volume, CC10 pan, CC70
 * duty or wave shape, CC75 decay, CC76 vibrato rate, CC78 sweep. The engines
 * start in different places (the Game Boy's decay is faster), so one CC
 * value can't do it. Sent as from src. */
void chips_default_cc(synth_src_t src, uint8_t channel, uint8_t cc);

/* Where a CC starts on a MIDI channel (0-15), for a display: the NES
 * engine's value if it plays the channel, else the Game Boy's, else 0.
 * Audio side, like the engines' settings. */
uint8_t chips_default_value(uint8_t channel, uint8_t cc);

/* Each engine's first MIDI channel (1-13, 0 = off), as last set. */
void chips_channels(uint8_t *nes_channel, uint8_t *gb_channel);

/* The next stereo sample: 24 bits, left-aligned in 32. */
void chips_render(int32_t *left, int32_t *right);

#ifdef __cplusplus
}
#endif
