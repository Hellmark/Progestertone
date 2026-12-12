/* MIDI byte-stream parser: turns a stream of MIDI bytes, as they come off
 * a 5-pin or TRS wire, into message pieces like the ones
 * usb_midi_packet_decode gives: a whole channel or system message, a
 * real-time byte, or up to 3 bytes of SysEx (the first piece starts with
 * F0, the last ends with F7). Handles running status, real-time bytes in
 * the middle of a message or a SysEx, and a SysEx cut short by another
 * status byte (closed with an F7, so nothing downstream waits for one).
 * Undefined status bytes (F4, F5, F9, FD) are dropped; F4 and F5 also end
 * running status. ble_midi_dec uses it too. Plain C with no ESP-IDF
 * dependency. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*midi_parser_fn)(const uint8_t *bytes, int len, void *ctx);

typedef struct {
    uint8_t status;   /* running status; 0 = none */
    uint8_t data[2];
    uint8_t need;     /* data bytes the current status takes */
    uint8_t have;
    bool in_sysex;
    uint8_t sx[3];    /* SysEx bytes not yet handed on */
    uint8_t sx_len;
    midi_parser_fn out;
    void *ctx;
} midi_parser_t;

void midi_parser_init(midi_parser_t *p, midi_parser_fn out, void *ctx);

/* Forgets running status and any SysEx in progress. */
void midi_parser_reset(midi_parser_t *p);

void midi_parser_byte(midi_parser_t *p, uint8_t b);

/* Hands on SysEx bytes held back while waiting to make a piece of 3.
 * Call when the bytes that have arrived so far are used up, so a SysEx
 * isn't sat on until more comes. */
void midi_parser_flush(midi_parser_t *p);

#ifdef __cplusplus
}
#endif
