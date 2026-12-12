#include "midi_router.h"

static const uint8_t s_routes[MIDI_SRC_COUNT] = {
    [MIDI_SRC_USB] = (1u << MIDI_OUT_TRS) | (1u << MIDI_OUT_BLE),
    [MIDI_SRC_BLE] = (1u << MIDI_OUT_TRS) | (1u << MIDI_OUT_USB),
    [MIDI_SRC_TRS] = (1u << MIDI_OUT_BLE) | (1u << MIDI_OUT_USB),
};

void midi_router_init(midi_router_t *r, midi_router_send_fn send, void *ctx)
{
    r->owner = -1;
    r->owner_ms = 0;
    r->held_head = 0;
    r->held_count = 0;
    r->dropped = 0;
    r->send = send;
    r->ctx = ctx;
}

static void deliver(midi_router_t *r, const midi_msg_t *m)
{
    if (m->src >= MIDI_SRC_COUNT) {
        return;
    }
    uint8_t routes = s_routes[m->src];
    for (int out = MIDI_OUT_TRS; out <= MIDI_OUT_USB; out++) {
        if (routes & (1u << out)) {
            r->send((midi_out_t)out, m->bytes, m->len, r->ctx);
        }
    }
}

/* Delivers m and keeps track of who holds an open SysEx. */
static void deliver_tracked(midi_router_t *r, const midi_msg_t *m, uint32_t ms)
{
    deliver(r, m);
    bool starts = m->bytes[0] == 0xF0;
    bool ends = false;
    for (int i = 0; i < m->len; i++) {
        if (m->bytes[i] == 0xF7) {
            ends = true;
        }
    }
    bool other_status = m->bytes[0] >= 0x80 && m->bytes[0] < 0xF8 && !starts && m->bytes[0] != 0xF7;

    if (starts && !ends) {
        r->owner = m->src;
        r->owner_ms = ms;
    } else if (r->owner == m->src) {
        if (ends || other_status) {
            r->owner = -1;
        } else {
            r->owner_ms = ms;
        }
    }
}

static void release_held(midi_router_t *r, uint32_t ms)
{
    while (r->held_count > 0) {
        midi_msg_t *m = &r->held[r->held_head];
        if (r->owner != -1 && r->owner != m->src) {
            return; /* a held message opened a SysEx; the rest wait for it */
        }
        midi_msg_t copy = *m;
        r->held_head = (r->held_head + 1) % MIDI_ROUTER_HOLD_MAX;
        r->held_count--;
        deliver_tracked(r, &copy, ms);
    }
}

void midi_router_in(midi_router_t *r, const midi_msg_t *m, uint32_t ms)
{
    if (m->len <= 0) {
        return;
    }
    if (m->len == 1 && m->bytes[0] >= 0xF8) {
        deliver(r, m); /* real time may go anywhere, even inside SysEx */
        return;
    }
    if (r->owner != -1 && r->owner != m->src) {
        if (r->held_count == MIDI_ROUTER_HOLD_MAX) {
            r->dropped++;
            return;
        }
        r->held[(r->held_head + r->held_count) % MIDI_ROUTER_HOLD_MAX] = *m;
        r->held_count++;
        return;
    }
    deliver_tracked(r, m, ms);
    if (r->owner == -1) {
        release_held(r, ms);
    }
}

void midi_router_tick(midi_router_t *r, uint32_t ms)
{
    if (r->owner != -1 && (uint32_t)(ms - r->owner_ms) >= MIDI_ROUTER_SYSEX_TIMEOUT_MS) {
        r->owner = -1;
        release_held(r, ms);
    }
}
