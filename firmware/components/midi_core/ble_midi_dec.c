#include "ble_midi_dec.h"

#include <stdbool.h>

void ble_midi_dec_init(ble_midi_dec_t *dec, ble_midi_dec_fn out, void *ctx)
{
    midi_parser_init(&dec->parser, out, ctx);
}

void ble_midi_dec_reset(ble_midi_dec_t *dec)
{
    midi_parser_reset(&dec->parser);
}

void ble_midi_dec_packet(ble_midi_dec_t *dec, const uint8_t *pkt, int len)
{
    if (len < 2 || !(pkt[0] & 0x80)) {
        return;
    }
    /* After the header, a byte with the top bit set is a timestamp unless
     * it follows one, when it is a status byte. Data bytes need no
     * timestamp (running status, or SysEx carrying on). */
    bool after_timestamp = false;
    for (int i = 1; i < len; i++) {
        uint8_t b = pkt[i];
        if ((b & 0x80) && !after_timestamp) {
            after_timestamp = true;
        } else {
            after_timestamp = false;
            midi_parser_byte(&dec->parser, b);
        }
    }
    midi_parser_flush(&dec->parser); /* don't sit on SysEx bytes until the next packet */
}
