#include "ble_midi_enc.h"

void ble_midi_enc_init(ble_midi_enc_t *enc, ble_midi_emit_fn emit, void *ctx)
{
    enc->emit = emit;
    enc->ctx = ctx;
    enc->max = 20;
    ble_midi_enc_reset(enc);
}

void ble_midi_enc_reset(ble_midi_enc_t *enc)
{
    enc->len = 0;
    enc->in_sysex = false;
}

void ble_midi_enc_flush(ble_midi_enc_t *enc)
{
    if (enc->len > 0) {
        enc->emit(enc->buf, enc->len, enc->ctx);
        enc->len = 0;
    }
}

void ble_midi_enc_set_max(ble_midi_enc_t *enc, int max)
{
    if (max < BLE_MIDI_PACKET_MIN) {
        max = BLE_MIDI_PACKET_MIN;
    } else if (max > BLE_MIDI_PACKET_MAX) {
        max = BLE_MIDI_PACKET_MAX;
    }
    if (enc->len > max) {
        ble_midi_enc_flush(enc);
    }
    enc->max = max;
}

/* Makes room for need more bytes, starting a new packet (header byte)
 * when there is none. */
static void reserve(ble_midi_enc_t *enc, uint32_t ms, int need)
{
    if (enc->len > 0 && enc->len + need > enc->max) {
        ble_midi_enc_flush(enc);
    }
    if (enc->len == 0) {
        enc->buf[enc->len++] = (uint8_t)(0x80 | ((ms >> 7) & 0x3F));
    }
}

static void put_stamped(ble_midi_enc_t *enc, uint32_t ms, uint8_t status)
{
    enc->buf[enc->len++] = (uint8_t)(0x80 | (ms & 0x7F));
    enc->buf[enc->len++] = status;
}

void ble_midi_enc_add(ble_midi_enc_t *enc, uint32_t ms, const uint8_t *bytes, int len)
{
    if (len <= 0) {
        return;
    }
    uint8_t first = bytes[0];
    bool whole_message = (first >= 0x80 && first < 0xF0) || (first > 0xF0 && first < 0xF7);

    if (whole_message) {
        reserve(enc, ms, 1 + len);
        put_stamped(enc, ms, first);
        for (int i = 1; i < len; i++) {
            enc->buf[enc->len++] = bytes[i];
        }
        enc->in_sysex = false;
        return;
    }

    /* SysEx pieces and real-time bytes, byte by byte. */
    for (int i = 0; i < len; i++) {
        uint8_t b = bytes[i];
        if (b >= 0x80) {
            reserve(enc, ms, 2);
            put_stamped(enc, ms, b);
            if (b == 0xF0) {
                enc->in_sysex = true;
            } else if (b == 0xF7) {
                enc->in_sysex = false;
            }
        } else if (enc->in_sysex) {
            reserve(enc, ms, 1);
            enc->buf[enc->len++] = b;
        }
        /* a data byte outside SysEx with no status has nowhere to go: dropped */
    }
}
