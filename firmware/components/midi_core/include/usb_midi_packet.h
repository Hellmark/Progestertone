/* USB-MIDI 1.0 event packets: 4 bytes, a header (cable number in the high
 * nibble, Code Index Number in the low nibble) and up to 3 MIDI bytes.
 * Plain C with no ESP-IDF dependency, so it also builds in the host tests. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define USB_MIDI_PACKET_SIZE 4

/* Number of MIDI bytes the packet carries, from its Code Index Number.
 * 0 for the reserved CINs 0x0 and 0x1, which also covers the all-zero
 * padding some devices put at the end of a transfer. */
int usb_midi_packet_len(uint8_t header);

/* Virtual cable number (0-15) of the packet. */
static inline uint8_t usb_midi_packet_cable(uint8_t header) { return header >> 4; }

/* Copies the MIDI bytes of one packet into out (room for 3) and returns
 * how many there are. SysEx arrives in pieces across several packets;
 * the pieces come out in order, ready to send byte for byte. */
int usb_midi_packet_decode(const uint8_t packet[USB_MIDI_PACKET_SIZE], uint8_t out[3]);

/* The other way: message pieces (as the decoders give them) to packets.
 * SysEx must go in exactly 3 bytes per packet until its end, so the
 * encoder holds back up to 2 SysEx bytes until it has 3 or sees F7. */
typedef struct {
    bool in_sysex;
    uint8_t sx[3];
    uint8_t sx_len;
} usb_midi_enc_t;

#define USB_MIDI_ENC_MAX_PACKETS 2 /* most packets one piece can produce */

static inline void usb_midi_enc_reset(usb_midi_enc_t *enc)
{
    enc->in_sysex = false;
    enc->sx_len = 0;
}

/* Encodes one piece for the given cable into out and returns how many
 * packets were written (0 to USB_MIDI_ENC_MAX_PACKETS). */
int usb_midi_enc_piece(usb_midi_enc_t *enc, uint8_t cable, const uint8_t *bytes, int len,
                       uint8_t out[USB_MIDI_ENC_MAX_PACKETS][USB_MIDI_PACKET_SIZE]);

#ifdef __cplusplus
}
#endif
