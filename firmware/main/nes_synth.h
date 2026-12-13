/* The NES 2A03 sound engine: two pulses, triangle and noise, the
 * nonlinear mixer and the console's output filters, played over MIDI.
 * The DSP is The_SynthNES's (its Pico sketch, firmware/The_SynthNES), copied
 * unchanged: fix a sound bug in both.
 *
 * Two sides, each to be used from one task only:
 *   control: synth_midi, synth_knob, synth_all_notes_off (the MIDI task)
 *   audio:   synth_render (the audio task)
 * The control side only writes a small shared struct that the audio side
 * reads, as the Pico version does across its two cores. Plain C++ with no
 * ESP-IDF dependency. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SYNTH_SAMPLE_RATE 48000

/* Where a message came from. Each source has its own SysEx state, so a
 * SysEx coming in on one can't be cut by a message from another. */
typedef enum {
    SYNTH_SRC_TRS,
    SYNTH_SRC_BLE,
    SYNTH_SRC_USB,
    SYNTH_SRC_SELF, /* made by the synth itself: arpeggiator steps, instrument macros */
    SYNTH_SRC_COUNT
} synth_src_t;

enum { SYNTH_KNOB_DUTY, SYNTH_KNOB_DECAY, SYNTH_KNOB_VIBRATO, SYNTH_KNOB_COUNT };

/* Power-on settings. Call before the audio task starts.
 * duo_mode: MIDI channel 1 plays both pulses (two notes at once);
 * otherwise channel 1 is Pulse 1 and channel 2 is Pulse 2. */
void synth_init(bool duo_mode);

/* One message piece as midi_parser gives it: a whole channel message, a
 * real-time byte, or up to 3 bytes of a SysEx in order. */
void synth_midi(synth_src_t src, const uint8_t *bytes, int len);

/* Forgets a SysEx partway in from src (its connection went away). */
void synth_midi_reset(synth_src_t src);

/* A knob has moved: value 0..4095. */
void synth_knob(int knob, int value);

/* Releases every voice. */
void synth_all_notes_off(void);

/* The next sample: 24 bits, left-aligned in 32. */
int32_t synth_render(void);

#ifdef __cplusplus
}
#endif
