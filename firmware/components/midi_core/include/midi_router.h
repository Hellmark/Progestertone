/* HRT's routing between sources and outputs:
 *
 *   USB keyboard -> TRS out, BLE out
 *   BLE in       -> TRS out, USB keyboard
 *   TRS in       -> BLE out, USB keyboard
 *
 * No source goes back out where it came in, so HRT itself can't loop.
 * Sources merge message by message. A SysEx can't be cut into, so while
 * one source is in the middle of one, the others' messages wait in a
 * small queue (real-time bytes still go straight through). A source that
 * goes quiet mid-SysEx for MIDI_ROUTER_SYSEX_TIMEOUT_MS loses its hold.
 * Plain C with no ESP-IDF dependency. */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    MIDI_SRC_USB,
    MIDI_SRC_BLE,
    MIDI_SRC_TRS,
    MIDI_SRC_COUNT,
} midi_src_t;

typedef enum {
    MIDI_OUT_TRS,
    MIDI_OUT_BLE,
    MIDI_OUT_USB,
} midi_out_t;

/* One message piece: a whole message, a real-time byte, or up to 3 bytes
 * of SysEx, as the decoders give them. */
typedef struct {
    uint8_t src;
    uint8_t len;
    uint8_t bytes[3];
} midi_msg_t;

typedef void (*midi_router_send_fn)(midi_out_t out, const uint8_t *bytes, int len, void *ctx);

#define MIDI_ROUTER_HOLD_MAX           64
#define MIDI_ROUTER_SYSEX_TIMEOUT_MS 1000

typedef struct {
    int owner;                  /* source mid-SysEx, or -1 */
    uint32_t owner_ms;          /* when the owner last sent something */
    midi_msg_t held[MIDI_ROUTER_HOLD_MAX];
    int held_head;
    int held_count;
    uint32_t dropped;           /* messages lost because the hold queue was full */
    midi_router_send_fn send;
    void *ctx;
} midi_router_t;

void midi_router_init(midi_router_t *r, midi_router_send_fn send, void *ctx);

/* Routes one piece; ms is a free-running millisecond clock. */
void midi_router_in(midi_router_t *r, const midi_msg_t *m, uint32_t ms);

/* Call now and then (at least every few hundred ms while a SysEx is
 * open) so a source that went quiet mid-SysEx stops holding up the rest. */
void midi_router_tick(midi_router_t *r, uint32_t ms);

#ifdef __cplusplus
}
#endif
