/* BLE-MIDI 1.0 packet decoder: turns the packets a central writes into
 * message pieces like the ones usb_midi_packet_decode gives: a whole
 * channel or system message, a real-time byte, or up to 3 bytes of SysEx
 * (the first piece starts with F0, the last ends with F7). Timestamps are
 * dropped; messages go out as soon as they arrive. Accepts running status
 * within and across packets and SysEx running over several packets. The
 * MIDI itself is parsed by midi_parser. Plain C with no ESP-IDF
 * dependency. */
#pragma once

#include <stdint.h>
#include "midi_parser.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef midi_parser_fn ble_midi_dec_fn;

typedef struct {
    midi_parser_t parser;
} ble_midi_dec_t;

void ble_midi_dec_init(ble_midi_dec_t *dec, ble_midi_dec_fn out, void *ctx);

/* Forgets running status and any SysEx in progress (on disconnect). */
void ble_midi_dec_reset(ble_midi_dec_t *dec);

/* Decodes one packet (one characteristic write). A packet whose first
 * byte is not a header is ignored. */
void ble_midi_dec_packet(ble_midi_dec_t *dec, const uint8_t *pkt, int len);

#ifdef __cplusplus
}
#endif
