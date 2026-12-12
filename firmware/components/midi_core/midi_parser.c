#include "midi_parser.h"

void midi_parser_init(midi_parser_t *p, midi_parser_fn out, void *ctx)
{
    p->out = out;
    p->ctx = ctx;
    midi_parser_reset(p);
}

void midi_parser_reset(midi_parser_t *p)
{
    p->status = 0;
    p->need = 0;
    p->have = 0;
    p->in_sysex = false;
    p->sx_len = 0;
}

void midi_parser_flush(midi_parser_t *p)
{
    if (p->sx_len > 0) {
        p->out(p->sx, p->sx_len, p->ctx);
        p->sx_len = 0;
    }
}

static void sx_put(midi_parser_t *p, uint8_t b)
{
    p->sx[p->sx_len++] = b;
    if (p->sx_len == 3) {
        midi_parser_flush(p);
    }
}

static void sx_end(midi_parser_t *p)
{
    if (p->in_sysex) {
        sx_put(p, 0xF7);
        midi_parser_flush(p);
        p->in_sysex = false;
    }
}

static void emit_message(midi_parser_t *p)
{
    uint8_t msg[3] = {p->status, p->data[0], p->data[1]};
    p->out(msg, 1 + p->need, p->ctx);
    p->have = 0;
    if (p->status >= 0xF0) {
        p->status = 0; /* system common does not run */
    }
}

static void status_byte(midi_parser_t *p, uint8_t b)
{
    if (b >= 0xF8) {
        if (b == 0xF9 || b == 0xFD) {
            return; /* undefined real time */
        }
        midi_parser_flush(p); /* keep the order of what came before */
        p->out(&b, 1, p->ctx);
        return;
    }
    if (b == 0xF7) {
        sx_end(p); /* a stray F7 does nothing */
        return;
    }
    sx_end(p); /* any other status byte cuts a SysEx short */
    p->have = 0;
    p->status = 0;
    if (b == 0xF0) {
        p->in_sysex = true;
        sx_put(p, 0xF0);
        return;
    }
    if (b == 0xF4 || b == 0xF5) {
        return; /* undefined system common */
    }
    p->status = b;
    if (b >= 0xF0) {
        p->need = (b == 0xF2) ? 2 : (b == 0xF1 || b == 0xF3) ? 1 : 0;
    } else {
        uint8_t kind = b & 0xF0;
        p->need = (kind == 0xC0 || kind == 0xD0) ? 1 : 2;
    }
    if (p->need == 0) {
        emit_message(p);
    }
}

static void data_byte(midi_parser_t *p, uint8_t b)
{
    if (p->in_sysex) {
        sx_put(p, b);
    } else if (p->status) {
        p->data[p->have++] = b;
        if (p->have == p->need) {
            emit_message(p);
        }
    }
    /* otherwise a data byte with no status: dropped */
}

void midi_parser_byte(midi_parser_t *p, uint8_t b)
{
    if (b & 0x80) {
        status_byte(p, b);
    } else {
        data_byte(p, b);
    }
}
