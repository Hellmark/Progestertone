#include "menu.h"

#include <stdio.h>
#include <string.h>
#include "menu_font.h"

#define HOLD_PENDING_MS 500  /* a value just sent is shown until the synth has caught up */
#define MESSAGE_MS      1500 /* how long a message stays in the top line */
#define FAST_STEP       8    /* a quick turn of a setting with 128 steps */

/* ---- the settings ---- */

enum {
    S_NONE,
    S_CHANNEL,
    S_PROGRAM,
    S_VOLUME,
    S_KIT_VOLUME,
    S_DUTY,
    S_DECAY,
    S_SWEEP,
    S_PAN,
    S_VIB_DEPTH,
    S_VIB_RATE,
    S_ARP,
    S_ARP_RATE,
    S_ARP_RANGE,
    S_CHORD,
    S_SCALE,
    S_ROOT,
    S_TEMPO,
    S_NES_CHANNEL,
    S_GB_CHANNEL,
    S_KIT_CHANNEL,
    S_KIT_CHIPS,
};

typedef struct {
    const char *name;
    uint8_t settings[MENU_ENCODERS];
} page_t;

static const page_t PAGES[] = {
    {"Play", {S_CHANNEL, S_PROGRAM, S_VOLUME, S_KIT_VOLUME}},
    {"Tone", {S_DUTY, S_DECAY, S_SWEEP, S_PAN}},
    {"Vibrato", {S_VIB_DEPTH, S_VIB_RATE, S_NONE, S_NONE}},
    {"Arp", {S_ARP, S_ARP_RATE, S_ARP_RANGE, S_CHORD}},
    {"Scale", {S_SCALE, S_ROOT, S_TEMPO, S_NONE}},
    {"Chips", {S_NES_CHANNEL, S_GB_CHANNEL, S_KIT_CHANNEL, S_KIT_CHIPS}},
};
#define PAGE_COUNT ((int)(sizeof(PAGES) / sizeof(PAGES[0])))

static const char *const ARPS[] = {"off", "up", "down", "up+down", "random", "as played"};
static const char *const RATES[] = {"1/4", "1/8", "1/8 trip", "1/16", "1/16 trip", "1/32", "15/s", "20/s", "30/s", "60/s"};
static const char *const CHORDS[] = {"off", "major", "minor", "7", "maj7", "m7", "sus2",
                                     "sus4", "dim", "aug", "power", "octave", "scale 3", "scale 7"};
static const char *const SCALES[] = {"off", "major", "minor", "harm minor", "dorian", "phrygian",
                                     "lydian", "mixolydian", "major pent", "minor pent", "blues"};
static const char *const NOTES[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
static const char *const DUTIES[] = {"12.5%", "25%", "50%", "75%"};
static const char *const WAVES[] = {"triangle", "saw", "square", "pulse 25%", "sine", "organ", "pulse 12%", "hollow"};
static const char *const PANS[] = {"left", "both", "right"};
static const uint8_t PAN_VALUES[] = {0, 64, 127};
static const char *const KIT_CHIPS[] = {"NES", "Game Boy", "NES/GB", "GB/NES"};
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

/* The Game Boy engine's sweep: 64 off, 8 speeds each way (gb_synth.cpp). */
#define SWEEPS 17
static uint8_t s_sweep_values[SWEEPS]; /* a CC value for each, -8..8 */

static int sweep_of(uint8_t val)
{
    int m = (int)val - 64;
    int a = m < 0 ? -m : m;
    if (a <= 2) {
        return 0;
    }
    if (a > 63) {
        a = 63;
    }
    int z = 1 + (a - 3) * 8 / 61;
    return m < 0 ? -z : z;
}

/* The synth's steps: a CC's range split evenly. */
static int zone(int val, int n) { return val * n / 128; }
static uint8_t center(int i, int n) { return (uint8_t)((i * 128 + 64) / n); }

/* ---- state ---- */

static menu_send_t s_send;
static bool s_duo;
static int s_page;
static int s_ch; /* the channel the menu edits, 0-15 */
static struct {
    int setting, ch, index;
    uint32_t at;
    bool on;
} s_pending[MENU_ENCODERS];
static char s_message[32];
static uint32_t s_message_at;

void menu_init(menu_send_t send, bool duo_mode)
{
    s_send = send;
    s_duo = duo_mode;
    s_page = 0;
    s_ch = 0;
    memset(s_pending, 0, sizeof(s_pending));
    s_message[0] = 0;
    for (int z = -8; z <= 8; z++) {
        /* the middle of the values that give this speed */
        int lo = -1, hi = -1;
        for (int v = 0; v < 128; v++) {
            if (sweep_of((uint8_t)v) == z) {
                if (lo < 0) {
                    lo = v;
                }
                hi = v;
            }
        }
        s_sweep_values[z + 8] = (uint8_t)((lo + hi) / 2);
    }
}

int menu_page(void) { return s_page; }
int menu_pages(void) { return PAGE_COUNT; }

static void send3(uint8_t a, uint8_t b, uint8_t c)
{
    const uint8_t m[3] = {a, b, c};
    s_send(m, 3);
}

static void send2(uint8_t a, uint8_t b)
{
    const uint8_t m[2] = {a, b};
    s_send(m, 2);
}

static void message(const char *text, uint32_t now_ms)
{
    snprintf(s_message, sizeof(s_message), "%s", text);
    s_message_at = now_ms;
}

/* ---- what plays on a channel ---- */

enum { V_NONE = -1, V_PULSE1, V_PULSE2, V_TONE, V_NOISE }; /* an engine's four channels */

static int voice(uint8_t first, int ch)
{
    if (!first) {
        return V_NONE;
    }
    int i = ch - (first - 1);
    return i >= 0 && i < 4 ? i : V_NONE;
}

static bool is_kit(const perform_view_t *v, int ch) { return v->kit_channel && ch == v->kit_channel - 1; }

/* The NES engine's voice on ch: in duo mode its channel 2 plays nothing. */
static int nes_voice(const perform_view_t *v, int ch)
{
    if (is_kit(v, ch)) {
        return V_NONE;
    }
    int n = voice(v->nes_channel, ch);
    return s_duo && n == V_PULSE2 ? V_NONE : n;
}

static int gb_voice(const perform_view_t *v, int ch)
{
    if (is_kit(v, ch)) {
        return V_NONE;
    }
    int g = voice(v->gb_channel, ch);
    return s_duo && g == V_PULSE2 ? V_NONE : g;
}

static bool is_pulse(int voice) { return voice == V_PULSE1 || voice == V_PULSE2; }

static void channel_text(const perform_view_t *v, int ch, char *buf, int size)
{
    static const char *const NES_NAMES[] = {"pulse 1", "pulse 2", "triangle", "noise"};
    static const char *const GB_NAMES[] = {"pulse 1", "pulse 2", "wave", "noise"};
    int n = nes_voice(v, ch), g = gb_voice(v, ch);
    const char *what;
    char both[16];
    if (is_kit(v, ch)) {
        what = "kit";
    } else if (n != V_NONE && g != V_NONE) {
        what = "NES+GB";
    } else if (n != V_NONE) {
        snprintf(both, sizeof(both), "NES %s", s_duo && n == V_PULSE1 ? "pulses" : NES_NAMES[n]);
        what = both;
    } else if (g != V_NONE) {
        snprintf(both, sizeof(both), "GB %s", s_duo && g == V_PULSE1 ? "pulses" : GB_NAMES[g]);
        what = both;
    } else {
        what = "-";
    }
    snprintf(buf, (size_t)size, "Ch %d %s", ch + 1, what);
}

/* ---- each setting: its label, its steps, where it is and what it sends ---- */

typedef struct {
    const char *label;
    int steps;   /* 0: not on this channel */
    int index;   /* where it is now, 0..steps-1 */
    bool many;   /* enough steps that a quick turn moves further */
} desc_t;

static void describe(const perform_view_t *v, int s, int ch, desc_t *d)
{
    const perform_chan_view_t *c = &v->ch[ch];
    int n = nes_voice(v, ch), g = gb_voice(v, ch);
    memset(d, 0, sizeof(*d));
    switch (s) {
    case S_CHANNEL:
        *d = (desc_t){"Channel", 16, ch, false};
        break;
    case S_PROGRAM: {
        int p = c->program;
        int i = p < PERFORM_INSTRUMENTS ? p : (p >= PERFORM_PRESET_FIRST && p < PERFORM_PRESET_FIRST + PERFORM_PRESETS) ? PERFORM_INSTRUMENTS + p - PERFORM_PRESET_FIRST : 0;
        *d = (desc_t){"Program", is_kit(v, ch) ? 0 : PERFORM_INSTRUMENTS + PERFORM_PRESETS, i, false};
        break;
    }
    case S_VOLUME:
        *d = (desc_t){"Volume", 128, is_kit(v, ch) ? v->kit_volume : c->cc7, true};
        break;
    case S_KIT_VOLUME:
        *d = (desc_t){"Kit volume", v->kit_channel ? 128 : 0, v->kit_volume, true};
        break;
    case S_DUTY:
        if (g == V_TONE) {
            *d = (desc_t){"Wave", 8, zone(c->cc70, 8), false};
        } else {
            *d = (desc_t){"Duty", is_pulse(n) || is_pulse(g) ? 4 : 0, zone(c->cc70, 4), false};
        }
        break;
    case S_DECAY:
        if (is_pulse(n) || n == V_NOISE) {
            *d = (desc_t){"Decay", 17, zone(c->cc75, 17), false};
        } else {
            *d = (desc_t){"Decay", is_pulse(g) || g == V_NOISE ? 8 : 0, zone(c->cc75, 8), false};
        }
        break;
    case S_SWEEP:
        *d = (desc_t){"Sweep", is_pulse(g) ? SWEEPS : 0, sweep_of(c->cc78) + 8, false};
        break;
    case S_PAN:
        *d = (desc_t){"Pan", g != V_NONE ? 3 : 0, c->cc10 < 43 ? 0 : c->cc10 > 84 ? 2 : 1, false};
        break;
    case S_VIB_DEPTH:
        *d = (desc_t){"Depth", n != V_NONE || g != V_NONE ? 128 : 0, c->cc1, true};
        break;
    case S_VIB_RATE:
        *d = (desc_t){"Rate", n != V_NONE || g != V_NONE ? 128 : 0, c->cc76, true};
        break;
    case S_ARP:
        *d = (desc_t){"Arpeggiator", is_kit(v, ch) ? 0 : COUNT(ARPS), c->arp, false};
        break;
    case S_ARP_RATE:
        *d = (desc_t){"Rate", is_kit(v, ch) ? 0 : COUNT(RATES), c->rate, false};
        break;
    case S_ARP_RANGE:
        *d = (desc_t){"Range", is_kit(v, ch) ? 0 : 4, c->octaves - 1, false};
        break;
    case S_CHORD:
        *d = (desc_t){"Chord", is_kit(v, ch) ? 0 : COUNT(CHORDS), c->chord, false};
        break;
    case S_SCALE:
        *d = (desc_t){"Scale", COUNT(SCALES), v->scale, false};
        break;
    case S_ROOT:
        *d = (desc_t){"Root", 12, v->root, false};
        break;
    case S_TEMPO: {
        int t = v->bpm - 60;
        *d = (desc_t){"Tempo", 128, t < 0 ? 0 : t > 127 ? 127 : t, true};
        break;
    }
    case S_NES_CHANNEL:
        *d = (desc_t){"NES", 14, v->nes_channel, false};
        break;
    case S_GB_CHANNEL:
        *d = (desc_t){"Game Boy", 14, v->gb_channel, false};
        break;
    case S_KIT_CHANNEL:
        *d = (desc_t){"Kit", 17, v->kit_channel, false};
        break;
    case S_KIT_CHIPS:
        *d = (desc_t){"Kit chips", v->kit_channel ? COUNT(KIT_CHIPS) : 0, v->kit_program, false};
        break;
    default:
        break;
    }
}

static void value_text(const perform_view_t *v, int s, int ch, int i, char *buf, int size)
{
    const size_t n = (size_t)size;
    switch (s) {
    case S_CHANNEL:
        snprintf(buf, n, "%d", i + 1);
        break;
    case S_PROGRAM:
        if (i < PERFORM_INSTRUMENTS) {
            snprintf(buf, n, "%s", perform_instrument_name(i));
        } else {
            int slot = i - PERFORM_INSTRUMENTS;
            snprintf(buf, n, (v->presets_set >> slot) & 1 ? "Preset %d" : "P%d empty", slot + 1);
        }
        break;
    case S_DUTY:
        snprintf(buf, n, "%s", gb_voice(v, ch) == V_TONE ? WAVES[i] : DUTIES[i]);
        break;
    case S_DECAY: {
        int top = (is_pulse(nes_voice(v, ch)) || nes_voice(v, ch) == V_NOISE) ? 16 : 7;
        if (i == top) {
            snprintf(buf, n, "hold");
        } else {
            snprintf(buf, n, "%d", i + 1);
        }
        break;
    }
    case S_SWEEP: {
        int z = i - 8;
        if (z == 0) {
            snprintf(buf, n, "off");
        } else {
            snprintf(buf, n, "%s %d", z < 0 ? "fall" : "rise", z < 0 ? -z : z);
        }
        break;
    }
    case S_PAN:
        snprintf(buf, n, "%s", PANS[i]);
        break;
    case S_VIB_RATE: {
        int tenths = (i * 120 + 63) / 127; /* 0-12 Hz */
        snprintf(buf, n, "%d.%d Hz", tenths / 10, tenths % 10);
        break;
    }
    case S_ARP:
        snprintf(buf, n, "%s", ARPS[i]);
        break;
    case S_ARP_RATE:
        snprintf(buf, n, "%s", RATES[i]);
        break;
    case S_ARP_RANGE:
        snprintf(buf, n, "%d oct", i + 1);
        break;
    case S_CHORD:
        snprintf(buf, n, "%s", CHORDS[i]);
        break;
    case S_SCALE:
        snprintf(buf, n, "%s", SCALES[i]);
        break;
    case S_ROOT:
        snprintf(buf, n, "%s", NOTES[i]);
        break;
    case S_TEMPO:
        if (v->external_clock) {
            snprintf(buf, n, "%d clock", v->bpm);
        } else {
            snprintf(buf, n, "%d bpm", i + 60);
        }
        break;
    case S_NES_CHANNEL:
    case S_GB_CHANNEL:
        if (i == 0) {
            snprintf(buf, n, "off");
        } else {
            snprintf(buf, n, "ch %d-%d", i, i + 3);
        }
        break;
    case S_KIT_CHANNEL:
        if (i == 0) {
            snprintf(buf, n, "off");
        } else {
            snprintf(buf, n, "ch %d", i);
        }
        break;
    case S_KIT_CHIPS:
        snprintf(buf, n, "%s", KIT_CHIPS[i]);
        break;
    default:
        snprintf(buf, n, "%d", i);
        break;
    }
}

static void send_setting(const perform_view_t *v, int s, int ch, int i)
{
    uint8_t cc = (uint8_t)(0xB0 | ch);
    uint8_t kit = (uint8_t)(v->kit_channel ? v->kit_channel - 1 : 0);
    switch (s) {
    case S_PROGRAM:
        send2((uint8_t)(0xC0 | ch), (uint8_t)(i < PERFORM_INSTRUMENTS ? i : PERFORM_PRESET_FIRST + i - PERFORM_INSTRUMENTS));
        break;
    case S_VOLUME:
        send3(cc, 7, (uint8_t)i);
        break;
    case S_KIT_VOLUME:
        send3((uint8_t)(0xB0 | kit), 7, (uint8_t)i);
        break;
    case S_DUTY:
        send3(cc, 70, center(i, gb_voice(v, ch) == V_TONE ? 8 : 4));
        break;
    case S_DECAY: {
        int steps = (is_pulse(nes_voice(v, ch)) || nes_voice(v, ch) == V_NOISE) ? 17 : 8;
        send3(cc, 75, center(i, steps));
        break;
    }
    case S_SWEEP:
        send3(cc, 78, s_sweep_values[i]);
        break;
    case S_PAN:
        send3(cc, 10, PAN_VALUES[i]);
        break;
    case S_VIB_DEPTH:
        send3(cc, 1, (uint8_t)i);
        break;
    case S_VIB_RATE:
        send3(cc, 76, (uint8_t)i);
        break;
    case S_ARP:
        send3(cc, PERFORM_CC_ARP_MODE, center(i, COUNT(ARPS)));
        break;
    case S_ARP_RATE:
        send3(cc, PERFORM_CC_ARP_RATE, center(i, COUNT(RATES)));
        break;
    case S_ARP_RANGE:
        send3(cc, PERFORM_CC_ARP_OCTAVES, center(i, 4));
        break;
    case S_CHORD:
        send3(cc, PERFORM_CC_CHORD, center(i, COUNT(CHORDS)));
        break;
    case S_SCALE:
        send3(cc, PERFORM_CC_SCALE, center(i, COUNT(SCALES)));
        break;
    case S_ROOT:
        send3(cc, PERFORM_CC_ROOT, center(i, 12));
        break;
    case S_TEMPO:
        send3(cc, PERFORM_CC_TEMPO, (uint8_t)i);
        break;
    case S_NES_CHANNEL:
        send3(cc, CHIPS_CC_NES_CHANNEL, (uint8_t)i);
        break;
    case S_GB_CHANNEL:
        send3(cc, CHIPS_CC_GB_CHANNEL, (uint8_t)i);
        break;
    case S_KIT_CHANNEL:
        send3(cc, PERFORM_CC_KIT_CHANNEL, (uint8_t)i);
        break;
    case S_KIT_CHIPS:
        send2((uint8_t)(0xC0 | kit), (uint8_t)i);
        break;
    default:
        break;
    }
}

/* Where a setting is: what was just sent, until the synth shows it. */
static int index_now(const perform_view_t *v, int enc, int s, int ch, const desc_t *d, uint32_t now_ms)
{
    if (s_pending[enc].on && s_pending[enc].setting == s && s_pending[enc].ch == ch &&
        now_ms - s_pending[enc].at < HOLD_PENDING_MS) {
        return s_pending[enc].index;
    }
    (void)v;
    return d->index;
}

/* ---- controls ---- */

void menu_turn(const perform_view_t *view, int encoder, int detents, bool fast, uint32_t now_ms)
{
    if (encoder < 0 || encoder >= MENU_ENCODERS || detents == 0) {
        return;
    }
    int s = PAGES[s_page].settings[encoder];
    desc_t d;
    describe(view, s, s_ch, &d);
    if (d.steps == 0) {
        return;
    }
    int now = index_now(view, encoder, s, s_ch, &d, now_ms);
    int next = now + detents * (d.many && fast ? FAST_STEP : 1);
    next = next < 0 ? 0 : next >= d.steps ? d.steps - 1 : next;
    if (next == now) {
        return;
    }
    if (s == S_CHANNEL) {
        s_ch = next;
        memset(s_pending, 0, sizeof(s_pending));
        return;
    }
    send_setting(view, s, s_ch, next);
    s_pending[encoder].setting = s;
    s_pending[encoder].ch = s_ch;
    s_pending[encoder].index = next;
    s_pending[encoder].at = now_ms;
    s_pending[encoder].on = true;
}

void menu_press(int encoder, uint32_t now_ms)
{
    (void)encoder;
    (void)now_ms;
    s_page = (s_page + 1) % PAGE_COUNT;
}

void menu_hold(const perform_view_t *view, int encoder, uint32_t now_ms)
{
    if (encoder >= 0 && encoder < MENU_ENCODERS && PAGES[s_page].settings[encoder] == S_PROGRAM) {
        int slot = view->ch[s_ch].preset;
        if (slot < 0 || is_kit(view, s_ch)) {
            message("Choose a preset first", now_ms);
            return;
        }
        send3((uint8_t)(0xB0 | s_ch), PERFORM_CC_SAVE, 127);
        send3((uint8_t)(0xB0 | s_ch), PERFORM_CC_SAVE, 0);
        char text[32];
        snprintf(text, sizeof(text), "Saved to preset %d", slot + 1);
        message(text, now_ms);
        return;
    }
    s_page = 0;
}

/* ---- drawing ---- */

static void pixel(uint8_t *fb, int x, int y)
{
    if (x >= 0 && x < MENU_W && y >= 0 && y < MENU_H) {
        fb[(y >> 3) * MENU_W + x] |= (uint8_t)(1u << (y & 7));
    }
}

#ifdef MENU_CHECK
int menu_cut_off; /* for the PC checks: text that didn't fit */
#endif

/* Text from x, y (its top row), cut off at x_end. Returns where it ended. */
static int text(uint8_t *fb, int x, int y, const char *s, bool big, int x_end)
{
    int w = big ? FONT_BIG_W : FONT_SMALL_W, h = big ? FONT_BIG_H : FONT_SMALL_H;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c < 32 || c > 126) {
            c = '?';
        }
        if (x + w > x_end) {
#ifdef MENU_CHECK
            menu_cut_off++;
#endif
            break;
        }
        const uint8_t *rows = big ? FONT_BIG[c - 32] : FONT_SMALL[c - 32];
        for (int r = 0; r < h; r++) {
            for (int col = 0; col < w; col++) {
                if ((rows[r] >> (w - 1 - col)) & 1) {
                    pixel(fb, x + col, y + r);
                }
            }
        }
        x += w;
    }
    return x;
}

static int text_width(const char *s, bool big) { return (int)strlen(s) * (big ? FONT_BIG_W : FONT_SMALL_W); }

void menu_draw(const perform_view_t *view, uint32_t now_ms, uint8_t fb[MENU_FB_SIZE])
{
    memset(fb, 0, MENU_FB_SIZE);
    char buf[32];

    /* Top line: the page, and the channel being edited (or a message). */
    if (s_message[0] && now_ms - s_message_at < MESSAGE_MS) {
        text(fb, 0, 0, s_message, false, MENU_W);
    } else {
        s_message[0] = 0;
        text(fb, 0, 0, PAGES[s_page].name, false, MENU_W);
        channel_text(view, s_ch, buf, sizeof(buf));
        text(fb, MENU_W - text_width(buf, false), 0, buf, false, MENU_W);
    }
    for (int x = 0; x < MENU_W; x++) {
        pixel(fb, x, 8);
    }
    for (int y = 10; y < MENU_H; y += 2) {
        pixel(fb, MENU_W / 2 - 1, y);
    }
    for (int x = 0; x < MENU_W; x += 2) {
        pixel(fb, x, 36);
    }

    /* Four settings, as the encoders sit. */
    for (int e = 0; e < MENU_ENCODERS; e++) {
        int s = PAGES[s_page].settings[e];
        if (s == S_NONE) {
            continue;
        }
        int x = (e & 1) ? MENU_W / 2 + 2 : 1;
        int y = (e & 2) ? 39 : 11;
        int x_end = (e & 1) ? MENU_W : MENU_W / 2 - 2;
        desc_t d;
        describe(view, s, s_ch, &d);
        text(fb, x, y, d.label, false, x_end);
        if (d.steps == 0) {
            text(fb, x, y + 10, "-", true, x_end);
            continue;
        }
        int i = index_now(view, e, s, s_ch, &d, now_ms);
        value_text(view, s, s_ch, i, buf, sizeof(buf));
        text(fb, x, y + 10, buf, true, x_end);
    }
}
