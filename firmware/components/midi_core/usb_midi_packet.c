#include "usb_midi_packet.h"

/* USB Device Class Definition for MIDI Devices 1.0, table 4-1. */
static const uint8_t cin_len[16] = {
    0, /* 0x0 reserved (misc function codes) */
    0, /* 0x1 reserved (cable events) */
    2, /* 0x2 two-byte System Common (MTC quarter frame, Song Select) */
    3, /* 0x3 three-byte System Common (Song Position Pointer) */
    3, /* 0x4 SysEx starts or continues */
    1, /* 0x5 single-byte System Common, or SysEx ends with 1 byte */
    2, /* 0x6 SysEx ends with 2 bytes */
    3, /* 0x7 SysEx ends with 3 bytes */
    3, /* 0x8 Note Off */
    3, /* 0x9 Note On */
    3, /* 0xA Poly Key Pressure */
    3, /* 0xB Control Change */
    2, /* 0xC Program Change */
    2, /* 0xD Channel Pressure */
    3, /* 0xE Pitch Bend */
    1, /* 0xF single byte (real time, or an unparsed byte) */
};

int usb_midi_packet_len(uint8_t header)
{
    return cin_len[header & 0x0F];
}

int usb_midi_packet_decode(const uint8_t packet[USB_MIDI_PACKET_SIZE], uint8_t out[3])
{
    int len = usb_midi_packet_len(packet[0]);
    for (int i = 0; i < len; i++) {
        out[i] = packet[1 + i];
    }
    return len;
}

static void put_packet(uint8_t pkt[USB_MIDI_PACKET_SIZE], uint8_t cable, uint8_t cin,
                       const uint8_t *bytes, int len)
{
    pkt[0] = (uint8_t)((cable << 4) | cin);
    for (int i = 0; i < 3; i++) {
        pkt[1 + i] = i < len ? bytes[i] : 0;
    }
}

int usb_midi_enc_piece(usb_midi_enc_t *enc, uint8_t cable, const uint8_t *bytes, int len,
                       uint8_t out[USB_MIDI_ENC_MAX_PACKETS][USB_MIDI_PACKET_SIZE])
{
    if (len <= 0) {
        return 0;
    }
    uint8_t first = bytes[0];
    int n = 0;

    if ((first >= 0x80 && first < 0xF0) || (first > 0xF0 && first < 0xF7)) {
        /* a whole channel or system common message */
        uint8_t cin;
        if (first < 0xF0) {
            cin = first >> 4;
        } else if (first == 0xF2) {
            cin = 0x3;
        } else if (first == 0xF1 || first == 0xF3) {
            cin = 0x2;
        } else {
            cin = 0x5;
        }
        usb_midi_enc_reset(enc); /* a status byte ends any SysEx */
        put_packet(out[n++], cable, cin, bytes, len);
        return n;
    }

    for (int i = 0; i < len; i++) {
        uint8_t b = bytes[i];
        if (b >= 0xF8) {
            put_packet(out[n++], cable, 0xF, &b, 1);
        } else if (b == 0xF0) {
            enc->in_sysex = true;
            enc->sx[0] = 0xF0;
            enc->sx_len = 1;
        } else if (b == 0xF7) {
            if (enc->in_sysex) {
                enc->sx[enc->sx_len++] = 0xF7;
                put_packet(out[n++], cable, (uint8_t)(0x4 + enc->sx_len), enc->sx, enc->sx_len);
                usb_midi_enc_reset(enc);
            }
        } else if (b < 0x80 && enc->in_sysex) {
            enc->sx[enc->sx_len++] = b;
            if (enc->sx_len == 3) {
                put_packet(out[n++], cable, 0x4, enc->sx, 3);
                enc->sx_len = 0;
            }
        }
        /* anything else (stray data, stray F7) is dropped */
    }
    return n;
}
