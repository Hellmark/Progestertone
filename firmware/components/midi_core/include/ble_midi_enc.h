/* BLE-MIDI 1.0 packet encoder. A packet starts with a header byte (the
 * top 6 bits of a 13-bit millisecond timestamp) and each message has a
 * timestamp byte (the low 7 bits) before its status. SysEx may run over
 * several packets: a continuing packet has a header and then data bytes.
 * Messages are packed together until the packet is full or the caller
 * flushes, so a chord goes out as one notification.
 * Plain C with no ESP-IDF dependency. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BLE_MIDI_PACKET_MAX 128 /* largest packet built, whatever the MTU */
#define BLE_MIDI_PACKET_MIN 5   /* header + timestamp + 3-byte message */

typedef void (*ble_midi_emit_fn)(const uint8_t *packet, int len, void *ctx);

typedef struct {
    uint8_t buf[BLE_MIDI_PACKET_MAX];
    int len;
    int max;        /* packet size limit: ATT MTU - 3, at least BLE_MIDI_PACKET_MIN */
    bool in_sysex;
    ble_midi_emit_fn emit;
    void *ctx;
} ble_midi_enc_t;

/* Starts empty with the 20-byte limit of the default 23-byte ATT MTU. */
void ble_midi_enc_init(ble_midi_enc_t *enc, ble_midi_emit_fn emit, void *ctx);

/* Drops anything unsent and any SysEx in progress (on disconnect). */
void ble_midi_enc_reset(ble_midi_enc_t *enc);

/* Sets the packet size limit, clamped to [BLE_MIDI_PACKET_MIN, BLE_MIDI_PACKET_MAX].
 * A packet already bigger than a new, smaller limit is sent first. */
void ble_midi_enc_set_max(ble_midi_enc_t *enc, int max);

/* Adds one message piece (as usb_midi_packet_decode gives them) stamped
 * with ms, a free-running millisecond clock. Sends the packet first if
 * the piece doesn't fit. A channel or system common message never splits
 * across packets; SysEx does. */
void ble_midi_enc_add(ble_midi_enc_t *enc, uint32_t ms, const uint8_t *bytes, int len);

/* Sends the packet being built, if there is one. */
void ble_midi_enc_flush(ble_midi_enc_t *enc);

#ifdef __cplusplus
}
#endif
