/* Running status for a 5-pin/TRS MIDI output: a channel message whose
 * status byte matches the last one sent goes out without it, which saves
 * a third of the bandwidth on dense streams (aftertouch, pitch bend).
 * Plain C with no ESP-IDF dependency. */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t status; /* last channel status sent; 0 = none in force */
} midi_running_status_t;

/* Forget the status in force, so the next channel message sends its
 * status byte in full (at startup, or after the output was interrupted). */
static inline void midi_running_status_reset(midi_running_status_t *rs) { rs->status = 0; }

/* Copies one message piece (as usb_midi_packet_decode gives them) into out,
 * leaving out a status byte the receiver already has. Returns how many
 * bytes to send. System common and SysEx end running status; real-time
 * bytes pass through and leave it alone, as the MIDI spec requires. */
int midi_running_status_filter(midi_running_status_t *rs, const uint8_t *in, int len, uint8_t *out);

#ifdef __cplusplus
}
#endif
