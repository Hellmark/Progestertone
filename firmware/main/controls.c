#include "controls.h"

#include <ctype.h>
#include <string.h>
#include "perform.h"

/* What a CC can be tied to. 0 is "its own CC", so a zeroed map passes
 * everything through. The rest are in key order (note % 24, plus one). */
enum {
    F_PASS,
    F_VOLUME, F_PAN, F_DUTY, F_SWEEP, F_DECAY, F_VIB_DEPTH, F_VIB_RATE, F_SUSTAIN,
    F_PROGRAM, F_SAVE, F_KIT_VOLUME, F_LEARN,
    F_ARP_MODE, F_ARP_RATE, F_ARP_OCTAVES, F_CHORD, F_SCALE, F_ROOT, F_TEMPO,
    F_KIT_CHANNEL, F_NES_CHANNEL, F_GB_CHANNEL,
    F_FORGET, /* an action while learning, never in a map */
    F_COUNT
};

typedef struct {
    const char *name;
    uint8_t cc;    /* the synth's CC it sends; 0 = something else (see send) */
    uint8_t steps; /* the knob's 0-127 is spread over 0..steps-1; 0 = as it comes */
} func_t;

static const func_t FUNCS[F_COUNT] = {
    [F_PASS] = {"its own CC", 0, 0},
    [F_VOLUME] = {"volume", 7, 0},
    [F_PAN] = {"pan", 10, 0},
    [F_DUTY] = {"duty or wave", 70, 0},
    [F_SWEEP] = {"sweep", 78, 0},
    [F_DECAY] = {"decay", 75, 0},
    [F_VIB_DEPTH] = {"vibrato depth", 1, 0},
    [F_VIB_RATE] = {"vibrato rate", 76, 0},
    [F_SUSTAIN] = {"sustain", 64, 0},
    [F_PROGRAM] = {"instrument or preset", 0, 0},
    [F_SAVE] = {"save preset", PERFORM_CC_SAVE, 0},
    [F_KIT_VOLUME] = {"kit volume", 0, 0},
    [F_LEARN] = {"learn", 0, 0},
    [F_ARP_MODE] = {"arpeggiator", PERFORM_CC_ARP_MODE, 0},
    [F_ARP_RATE] = {"arpeggiator rate", PERFORM_CC_ARP_RATE, 0},
    [F_ARP_OCTAVES] = {"arpeggiator octaves", PERFORM_CC_ARP_OCTAVES, 0},
    [F_CHORD] = {"chord", PERFORM_CC_CHORD, 0},
    [F_SCALE] = {"scale", PERFORM_CC_SCALE, 0},
    [F_ROOT] = {"root", PERFORM_CC_ROOT, 0},
    [F_TEMPO] = {"tempo", PERFORM_CC_TEMPO, 0},
    [F_KIT_CHANNEL] = {"kit channel", PERFORM_CC_KIT_CHANNEL, 17},    /* 0-16 */
    [F_NES_CHANNEL] = {"NES channel", CHIPS_CC_NES_CHANNEL, 14},      /* 0-13 */
    [F_GB_CHANNEL] = {"Game Boy channel", CHIPS_CC_GB_CHANNEL, 14},   /* 0-13 */
    [F_FORGET] = {"forget this keyboard's knobs", 0, 0},
};

/* With the 9 instruments and 16 presets, a knob turned through programs
 * skips 9-15, which mean nothing. */
#define KNOB_PROGRAMS (PERFORM_INSTRUMENTS + PERFORM_PRESETS)

/* Keyboards known by their USB product name (the start of it, any case). */
typedef struct {
    const char *name;
    uint16_t cables;          /* the USB-MIDI cables to take, a bit each */
    const uint8_t *not_knobs; /* CCs from its buttons and the like, which knob learn leaves alone; 0 ends the list */
} profile_t;

/* The MPK mini IV's pad bank button (CC12), the main dial's click (CC13)
 * and turns (CC14, relative: 1 up, 127 down) and bank - and + (CC80, CC81). */
static const uint8_t MPK_MINI_IV_NOT_KNOBS[] = {12, 13, 14, 80, 81, 0};

static const profile_t PROFILES[] = {
    /* Port 1 carries the keys, pads, wheels, pedal, knobs and the buttons
     * above; ports 2-4 the DAW, plugin and transport controls, port 5 the
     * MIDI out. */
    {"MPK mini IV", 0x0001, MPK_MINI_IV_NOT_KNOBS},
};

/* The maps as kept in flash. maps[0] is the shared one (no name). */
typedef struct {
    char name[CONTROLS_NAME_LEN]; /* "" = free (or the shared one) */
    uint16_t stamp;               /* when last learned into: the oldest goes when a new keyboard needs room */
    uint8_t fn[128];              /* per CC */
} kmap_t;

#define BLOB_VERSION 1
#define MAPS         (1 + CONTROLS_KEYBOARDS)

typedef struct {
    uint8_t version;
    uint8_t spare;
    kmap_t maps[MAPS];
} blob_t;

static blob_t s_blob;

typedef struct {
    char name[CONTROLS_NAME_LEN];
    bool present;
    uint16_t cables;
    const uint8_t *not_knobs; /* from its profile, or NULL */
    int map;               /* index in s_blob.maps */
    uint8_t held[128 / 8]; /* keys pressed while learning, whose note-offs are left out too */
} port_t;

static controls_out_t s_out;
static port_t s_ports[CONTROLS_PORTS];
static bool s_changed;
static uint16_t s_clock; /* the newest stamp */
static uint8_t s_last_program[16]; /* what a program knob last sent per channel; 0xFF = nothing */

static struct {
    bool on;
    bool knob;      /* a knob has moved */
    int knob_port;
    uint8_t knob_cc;
    bool key;       /* a key has been pressed */
    uint8_t key_fn;
} s_learn;

/* ---- maps ---- */

static void map_reset(kmap_t *m)
{
    memset(m, 0, sizeof(*m));
    m->fn[CONTROLS_CC_LEARN] = F_LEARN;
}

static bool name_starts(const char *name, const char *prefix)
{
    for (; *prefix; name++, prefix++) {
        if (tolower((unsigned char)*name) != tolower((unsigned char)*prefix)) {
            return false;
        }
    }
    return true;
}

static int find_map(const char *name)
{
    if (!name[0]) {
        return 0;
    }
    for (int i = 1; i < MAPS; i++) {
        if (strcmp(s_blob.maps[i].name, name) == 0) {
            return i;
        }
    }
    return 0;
}

static void ports_refresh(void)
{
    for (int i = 0; i < CONTROLS_PORTS; i++) {
        s_ports[i].map = s_ports[i].present ? find_map(s_ports[i].name) : 0;
    }
}

/* The map a binding on port goes into: a keyboard on the USB host gets one
 * of its own (a copy of the shared one to start), in a free place or the
 * one learned into longest ago. */
static int own_map(int port)
{
    port_t *p = &s_ports[port];
    if (port < CONTROLS_PORT_HOST || !p->present || !p->name[0]) {
        return 0;
    }
    if (p->map) {
        return p->map;
    }
    int pick = 1;
    for (int i = 1; i < MAPS; i++) {
        if (!s_blob.maps[i].name[0]) {
            pick = i;
            break;
        }
        if ((uint16_t)(s_clock - s_blob.maps[i].stamp) > (uint16_t)(s_clock - s_blob.maps[pick].stamp)) {
            pick = i;
        }
    }
    kmap_t *m = &s_blob.maps[pick];
    memcpy(m->fn, s_blob.maps[0].fn, sizeof(m->fn));
    strcpy(m->name, p->name);
    ports_refresh();
    return pick;
}

static void bind(int port, uint8_t cc, uint8_t fn)
{
    kmap_t *m = &s_blob.maps[own_map(port)];
    m->fn[cc] = fn;
    m->stamp = ++s_clock;
    s_changed = true;
}

static void forget(int port)
{
    int i = s_ports[port].map;
    map_reset(&s_blob.maps[i]); /* a keyboard's own map is freed; the shared one goes back to out of the box */
    ports_refresh();
    s_changed = true;
}

/* ---- learning ---- */

static void learn_try(void)
{
    if (s_learn.knob && s_learn.key) {
        bind(s_learn.knob_port, s_learn.knob_cc, s_learn.key_fn);
        s_learn.knob = s_learn.key = false;
    }
}

static void learn_key(int port, uint8_t note)
{
    int slot = note % 24;
    uint8_t fn = slot == 23 ? F_PASS : (uint8_t)(slot + 1);
    if (fn == F_FORGET) {
        forget(port);
        s_learn.knob = s_learn.key = false;
        return;
    }
    s_learn.key = true;
    s_learn.key_fn = fn;
    learn_try();
}

static void learn_button(bool down)
{
    if (down != s_learn.on) {
        s_learn.on = down;
        s_learn.knob = s_learn.key = false;
    }
}

/* ---- MIDI ---- */

static void send(synth_src_t src, uint8_t status, uint8_t a, uint8_t b, int len)
{
    const uint8_t bytes[3] = {status, a, b};
    s_out(src, bytes, len);
}

static bool not_knob(int port, uint8_t num)
{
    const uint8_t *n = s_ports[port].not_knobs;
    for (; n && *n; n++) {
        if (*n == num) {
            return true;
        }
    }
    return false;
}

static void control(int port, synth_src_t src, uint8_t ch, uint8_t num, uint8_t value)
{
    uint8_t fn = s_blob.maps[s_ports[port].map].fn[num];
    if (num >= 120) {
        fn = F_PASS; /* the channel mode messages (all notes off and the like) always mean what they say */
    }
    if (fn == F_LEARN) {
        learn_button(value >= 64);
        return;
    }
    if (s_learn.on && num < 120) {
        if (not_knob(port, num)) {
            return; /* a button pressed while learning: left out, as the knobs are */
        }
        s_learn.knob = true;
        s_learn.knob_port = port;
        s_learn.knob_cc = num;
        learn_try();
        return;
    }
    const func_t *f = &FUNCS[fn];
    switch (fn) {
    case F_PASS:
        send(src, 0xB0 | ch, num, value, 3);
        break;
    case F_PROGRAM: {
        int i = value * KNOB_PROGRAMS / 128;
        uint8_t program = (uint8_t)(i < PERFORM_INSTRUMENTS ? i : i - PERFORM_INSTRUMENTS + PERFORM_PRESET_FIRST);
        if (program != s_last_program[ch]) {
            s_last_program[ch] = program;
            send(src, 0xC0 | ch, program, 0, 2);
        }
        break;
    }
    case F_KIT_VOLUME: {
        uint8_t kit = perform_kit_channel();
        if (kit) {
            send(src, 0xB0 | (kit - 1), 7, value, 3);
        }
        break;
    }
    default:
        send(src, 0xB0 | ch, f->cc, f->steps ? (uint8_t)(value * f->steps / 128) : value, 3);
        break;
    }
}

void controls_midi(int port, uint8_t cable, synth_src_t src, const uint8_t *bytes, int len)
{
    if (port < 0 || port >= CONTROLS_PORTS || len <= 0) {
        return;
    }
    port_t *p = &s_ports[port];
    if (!((p->cables >> (cable & 15)) & 1)) {
        return;
    }
    uint8_t status = bytes[0];
    if (status < 0x80 || status >= 0xF0 || len < 2) {
        s_out(src, bytes, len); /* SysEx pieces, clock and the rest of the system messages */
        return;
    }
    uint8_t type = status & 0xF0, ch = status & 0x0F;
    if (type == 0x90 || type == 0x80) {
        uint8_t note = bytes[1] & 0x7F;
        uint8_t bit = (uint8_t)(1u << (note & 7));
        bool on = type == 0x90 && len >= 3 && bytes[2];
        bool held = p->held[note >> 3] & bit;
        if (on && s_learn.on) {
            p->held[note >> 3] |= bit;
            learn_key(port, note);
            return;
        }
        if (held) {
            p->held[note >> 3] &= (uint8_t)~bit;
            if (!on) {
                return; /* the key picked a setting: its note-off goes nowhere */
            }
        }
    } else if (type == 0xB0 && len >= 3) {
        control(port, src, ch, bytes[1] & 0x7F, bytes[2] & 0x7F);
        return;
    } else if (type == 0xC0) {
        s_last_program[ch] = bytes[1];
    }
    s_out(src, bytes, len);
}

/* ---- the rest ---- */

void controls_init(controls_out_t out)
{
    s_out = out;
    memset(&s_blob, 0, sizeof(s_blob));
    s_blob.version = BLOB_VERSION;
    for (int i = 0; i < MAPS; i++) {
        map_reset(&s_blob.maps[i]);
    }
    memset(s_ports, 0, sizeof(s_ports));
    for (int i = 0; i < CONTROLS_PORTS; i++) {
        s_ports[i].cables = 0xFFFF;
        s_ports[i].present = i < CONTROLS_PORT_HOST;
    }
    memset(s_last_program, 0xFF, sizeof(s_last_program));
    memset(&s_learn, 0, sizeof(s_learn));
    s_changed = false;
    s_clock = 0;
}

bool controls_load(const void *blob, size_t size)
{
    if (size != sizeof(s_blob)) {
        return false;
    }
    blob_t b;
    memcpy(&b, blob, size);
    if (b.version != BLOB_VERSION || b.maps[0].name[0]) {
        return false;
    }
    for (int i = 0; i < MAPS; i++) {
        if (b.maps[i].name[CONTROLS_NAME_LEN - 1]) {
            return false;
        }
        for (int c = 0; c < 128; c++) {
            if (b.maps[i].fn[c] >= F_FORGET) {
                return false;
            }
        }
    }
    s_blob = b;
    s_clock = 0;
    for (int i = 0; i < MAPS; i++) {
        if (s_blob.maps[i].stamp > s_clock) {
            s_clock = s_blob.maps[i].stamp;
        }
    }
    ports_refresh();
    return true;
}

const void *controls_blob(size_t *size)
{
    *size = sizeof(s_blob);
    return &s_blob;
}

bool controls_changed(void)
{
    bool c = s_changed;
    s_changed = false;
    return c;
}

bool controls_port_name(int port, const char *name)
{
    if (port < CONTROLS_PORT_HOST || port >= CONTROLS_PORTS) {
        return false;
    }
    port_t *p = &s_ports[port];
    bool present = name != NULL;
    if (!name) {
        name = "";
    }
    if (present == p->present && strncmp(p->name, name, CONTROLS_NAME_LEN - 1) == 0) {
        return false;
    }
    memset(p, 0, sizeof(*p));
    p->present = present;
    strncpy(p->name, name, CONTROLS_NAME_LEN - 1);
    p->cables = 0xFFFF;
    for (size_t i = 0; i < sizeof(PROFILES) / sizeof(PROFILES[0]); i++) {
        if (name_starts(p->name, PROFILES[i].name)) {
            p->cables = PROFILES[i].cables;
            p->not_knobs = PROFILES[i].not_knobs;
        }
    }
    p->map = find_map(p->name);
    if (s_learn.knob && s_learn.knob_port == port) {
        s_learn.knob = false;
    }
    return true;
}

bool controls_port_own_map(int port)
{
    return port >= 0 && port < CONTROLS_PORTS && s_ports[port].map != 0;
}

bool controls_learning(void)
{
    return s_learn.on;
}

const char *controls_key_name(int note)
{
    int slot = (note & 0x7F) % 24;
    return FUNCS[slot == 23 ? F_PASS : slot + 1].name;
}
