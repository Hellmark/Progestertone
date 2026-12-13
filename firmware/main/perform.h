/* What a player adds on top of the sound chips: an arpeggiator that follows
 * MIDI clock, a chord on every key, a scale to keep notes in, the sustain
 * pedal, and instruments (volume, duty, arpeggio and pitch macros, picked
 * with Program Change). It sits between the MIDI inputs and the chips
 * layer and plays the engines with MIDI only, so the engines don't know it
 * is there; with everything at its power-on setting it passes MIDI through
 * as it comes.
 *
 * Per MIDI channel:
 *   CC64  sustain pedal: released keys keep sounding (and keep the arpeggiator going)
 *   CC104 arpeggiator: off, up, down, up and down, random, in the order played
 *   CC105 arpeggiator rate: 1/4, 1/8, 1/8T, 1/16, 1/16T, 1/32 of the tempo, or every
 *         4, 3, 2 or 1 frames (15, 20, 30, 60 Hz), tied with no new attack
 *   CC106 arpeggiator octaves: 1-4
 *   CC107 chord on every key: off, major, minor, 7, maj7, m7, sus2, sus4, dim, aug,
 *         power, octave, scale triad, scale 7th. With the arpeggiator off, the
 *         chord plays as the chip chord: one note a frame, tied.
 *   Program Change: instrument (0 = none)
 * On any MIDI channel:
 *   CC108 scale: off, major, minor, harmonic minor, dorian, phrygian, lydian,
 *         mixolydian, major pentatonic, minor pentatonic, blues
 *   CC109 the scale's root, C to B
 *   CC110 tempo when no MIDI clock comes in: value + 60 bpm (60-187); clock sets it too
 *
 * Two sides, as the engines: the control calls queue what they are given
 * (from the MIDI task), and perform_render (the audio task) carries it out
 * at the sample it reaches, so the arpeggiator and the macros are timed to
 * the sample and only the audio task touches the engines. Plain C++ with no
 * ESP-IDF dependency. */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "chips.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PERFORM_CC_SUSTAIN     64
#define PERFORM_CC_ARP_MODE    104
#define PERFORM_CC_ARP_RATE    105
#define PERFORM_CC_ARP_OCTAVES 106
#define PERFORM_CC_CHORD       107
#define PERFORM_CC_SCALE       108
#define PERFORM_CC_ROOT        109
#define PERFORM_CC_TEMPO       110

#define PERFORM_INSTRUMENTS    9 /* programs 0 (none) to 8 */

/* Power-on settings, and the chips' (see chips_init). Call before the
 * audio task starts. */
void perform_init(bool duo_mode, uint8_t nes_channel, uint8_t gb_channel);

/* Control side. Each returns false if the queue is full: call it again
 * shortly. */
bool perform_midi(synth_src_t src, const uint8_t *bytes, int len); /* a midi_parser piece */
bool perform_midi_reset(synth_src_t src);                          /* src's connection went away */
bool perform_knob(int knob, int value);                            /* value 0..4095 */
bool perform_all_notes_off(void);                                  /* every key, pedal and arpeggio */

/* Each engine's first MIDI channel (1-13, 0 = off), as last set. */
void perform_channels(uint8_t *nes_channel, uint8_t *gb_channel);

/* An instrument's name, for a display; NULL past the last. */
const char *perform_instrument_name(int program);

/* Audio side: the next stereo sample. */
void perform_render(int32_t *left, int32_t *right);

#ifdef __cplusplus
}
#endif
