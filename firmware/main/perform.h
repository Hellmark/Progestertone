/* What a player adds on top of the sound chips: an arpeggiator that follows
 * MIDI clock, a chord on every key, a scale to keep notes in, the sustain
 * pedal, instruments (volume, duty, arpeggio and pitch macros, picked with
 * Program Change), presets of a channel's settings, and a kit of drums and
 * sound effects on a MIDI channel of its own. It sits between the MIDI
 * inputs and the chips layer and plays the engines with MIDI only, so the
 * engines don't know it is there; with everything at its power-on setting it
 * passes MIDI through as it comes, apart from the kit's channel.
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
 *   CC112 pressed (to 64 or more): saves the channel's settings into the
 *         user preset last chosen on it; nothing until one has been
 *   Program Change 0-8: instrument (0 = none); 9-15: none
 *   Program Change 16-31: user preset 1-16, the channel's instrument,
 *         arpeggiator, chord and CC7/1/70/75/76/10/78 as saved. An empty one
 *         keeps the settings as they are, ready to be saved into it.
 * On any MIDI channel:
 *   CC108 scale: off, major, minor, harmonic minor, dorian, phrygian, lydian,
 *         mixolydian, major pentatonic, minor pentatonic, blues
 *   CC109 the scale's root, C to B
 *   CC110 tempo when no MIDI clock comes in: value + 60 bpm (60-187); clock sets it too
 *   CC111 the kit's MIDI channel: 1-16, 0 = no kit
 * On the kit's channel (10 unless set otherwise):
 *   keys 35-59: drums, the General MIDI drum map; lower keys repeat them two octaves up
 *   keys 60-71: sound effects; each octave above plays them an octave higher (two at most)
 *   Program Change: which chip plays them: 0 both on the NES, 1 both on the
 *         Game Boy, 2 drums NES and effects Game Boy, 3 the other way round
 *   CC7 the kit's volume; CC120/123 stop it
 * Drums take the engine's triangle (or wave) and noise channels while they
 * sound, effects its pulse channel (pulse 2 with duo mode off), as games
 * did; whatever the player holds there comes back when they end.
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
#define PERFORM_CC_KIT_CHANNEL 111
#define PERFORM_CC_SAVE        112

#define PERFORM_INSTRUMENTS    9  /* programs 0 (none) to 8 */
#define PERFORM_PRESET_FIRST   16 /* user presets are programs 16 to 31 */
#define PERFORM_PRESETS        16
#define PERFORM_PRESET_SIZE    16 /* bytes in a saved preset */
#define PERFORM_KIT_PROGRAMS   4

/* Power-on settings, and the chips' (see chips_init). kit_channel: 1-16,
 * 0 = no kit. Call before the audio task starts. */
void perform_init(bool duo_mode, uint8_t nes_channel, uint8_t gb_channel, uint8_t kit_channel);

/* A preset kept in flash, put back at power-on: call after perform_init and
 * before the audio task starts. slot 0-15 is program 16-31. */
void perform_preset_load(int slot, const uint8_t *data);

/* Control side. Each returns false if the queue is full: call it again
 * shortly. */
bool perform_midi(synth_src_t src, const uint8_t *bytes, int len); /* a midi_parser piece */
bool perform_midi_reset(synth_src_t src);                          /* src's connection went away */
bool perform_knob(int knob, int value);                            /* value 0..4095 */
bool perform_all_notes_off(void);                                  /* every key, pedal, arpeggio and kit sound */

/* Control side: a preset the player has just saved, to keep in flash.
 * Returns false when there is none. */
bool perform_preset_saved(int *slot, uint8_t *data);

/* Each engine's first MIDI channel (1-13, 0 = off), as last set. */
void perform_channels(uint8_t *nes_channel, uint8_t *gb_channel);

/* The kit's MIDI channel (1-16, 0 = no kit), as last set. */
uint8_t perform_kit_channel(void);

/* A channel's settings as the player last set them, for a display. A CC
 * the player hasn't set shows where the engine on the channel starts. */
typedef struct {
    uint8_t program;    /* the last Program Change: 0-8 instrument, 16-31 preset, others none */
    uint8_t instrument; /* 0-8 */
    int8_t preset;      /* where CC112 saves: 0-15 (program 16-31), -1 none yet */
    uint8_t arp, rate, octaves, chord; /* arp, rate and chord as steps from 0; octaves 1-4 */
    uint8_t cc1, cc7, cc10, cc70, cc75, cc76, cc78;
} perform_chan_view_t;

typedef struct {
    perform_chan_view_t ch[16];
    uint16_t presets_set;  /* a bit per preset that holds something */
    uint16_t bpm;          /* the tempo, from MIDI clock when it comes */
    bool external_clock;
    uint8_t scale, root;   /* steps from 0 */
    uint8_t kit_channel;   /* 1-16, 0 = no kit */
    uint8_t kit_program;   /* 0-3 */
    uint8_t kit_volume;
    uint8_t nes_channel, gb_channel; /* 1-13, 0 = off */
} perform_view_t;

/* Any task: a copy of the settings as the audio side last left them. */
void perform_view(perform_view_t *out);

/* Names, for a display; NULL past the last. */
const char *perform_instrument_name(int program);
const char *perform_drum_name(int key);       /* on the kit's channel: a drum or an effect */

/* Audio side: the next stereo sample. */
void perform_render(int32_t *left, int32_t *right);

#ifdef __cplusplus
}
#endif
