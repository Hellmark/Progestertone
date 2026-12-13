/* PC checks for menu.c: what each encoder sends, the pages, saving, that
 * every value fits its place on the screen, and pictures of the pages.
 *
 *   check [folder]   with a folder, writes each page there as a PBM */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "menu.h"

extern int menu_cut_off;

static const char *const NAMES[] = {"None", "Pluck", "Soft", "PWM", "Blip", "Vibrato", "Rise", "Tremolo", "Shapes"};
const char *perform_instrument_name(int program)
{
    return program >= 0 && program < PERFORM_INSTRUMENTS ? NAMES[program] : NULL;
}

/* What the menu sent, as text: "B0 07 7e, C0 01" */
static char out[8192];
static void collect(const uint8_t *bytes, int len)
{
    char piece[16];
    int n = snprintf(piece, sizeof(piece), "%s%02X", out[0] ? ", " : "", bytes[0]);
    for (int i = 1; i < len; i++) {
        n += snprintf(piece + n, sizeof(piece) - (size_t)n, " %02x", bytes[i]);
    }
    if (strlen(out) + strlen(piece) < sizeof(out)) {
        strcat(out, piece);
    }
}

static int fails;
static void expect(const char *what, const char *want)
{
    if (strcmp(out, want) == 0) {
        printf("ok   %s\n", what);
    } else {
        printf("FAIL %s\n     got  [%s]\n     want [%s]\n", what, out, want);
        fails++;
    }
    out[0] = 0;
}
static void check(const char *what, int ok)
{
    printf(ok ? "ok   %s\n" : "FAIL %s\n", what);
    fails += !ok;
}

/* The synth as it starts: NES on 1-4, Game Boy on 5-8, the kit on 10. */
static perform_view_t v;
static void power_on(void)
{
    memset(&v, 0, sizeof(v));
    for (int ch = 0; ch < 16; ch++) {
        perform_chan_view_t *c = &v.ch[ch];
        c->preset = -1;
        c->rate = 3;
        c->octaves = 1;
        c->cc7 = 127;
        c->cc10 = 64;
        c->cc76 = 53;
        c->cc78 = 64;
        c->cc70 = ch == 6 ? 0 : 64;
        c->cc75 = ch >= 4 && ch < 8 ? 16 : 64;
    }
    v.bpm = 120;
    v.kit_channel = 10;
    v.kit_volume = 127;
    v.nes_channel = 1;
    v.gb_channel = 5;
}

static uint32_t t = 1000;
static void turn(int enc, int detents) { menu_turn(&v, enc, detents, false, t += 10); }
static void fast(int enc, int detents) { menu_turn(&v, enc, detents, true, t += 10); }
static void press(void) { menu_press(0, t += 10); }
static void to_page(int page)
{
    while (menu_page() != page) {
        press();
    }
}
static void to_channel(int ch)
{
    to_page(0);
    turn(0, -20);
    turn(0, ch);
}
static void later(void) { t += 2000; } /* past the time a sent value is held */

static void write_pbm(const char *folder, const char *name)
{
    uint8_t fb[MENU_FB_SIZE];
    menu_draw(&v, t, fb);
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.pbm", folder, name);
    FILE *f = fopen(path, "w");
    if (!f) {
        printf("FAIL can't write %s\n", path);
        fails++;
        return;
    }
    fprintf(f, "P1\n%d %d\n", MENU_W, MENU_H);
    for (int y = 0; y < MENU_H; y++) {
        for (int x = 0; x < MENU_W; x++) {
            fputc((fb[(y >> 3) * MENU_W + x] >> (y & 7)) & 1 ? '1' : '0', f);
        }
        fputc('\n', f);
    }
    fclose(f);
}

int main(int argc, char **argv)
{
    power_on();
    menu_init(collect, true);
    check("six pages, starting on Play", menu_pages() == 6 && menu_page() == 0);

    /* Play: volume, held while the synth catches up, faster when quick */
    turn(2, -1);
    turn(2, -1);
    fast(2, -1);
    expect("volume down one, again, then quickly", "B0 07 7e, B0 07 7d, B0 07 75");
    later();
    turn(2, 1);
    expect("later on, from where the synth is", "");
    turn(1, 1);
    turn(1, 8);
    turn(1, 30);
    expect("program: an instrument, then preset 1, then the last preset", "C0 01, C0 10, C0 1f");

    /* Saving into the preset with a held push on Program */
    menu_hold(&v, 1, t += 10);
    expect("no preset chosen yet: nothing saved", "");
    v.ch[0].preset = 2;
    menu_hold(&v, 1, t += 10);
    expect("held: saved", "B0 70 7f, B0 70 00");
    check("and still on Play", menu_page() == 0);

    /* Pages */
    press();
    check("a push: the next page", menu_page() == 1);
    to_page(5);
    press();
    check("round to the first again", menu_page() == 0);
    to_page(3);
    menu_hold(&v, 0, t += 10);
    check("a held push elsewhere: the first page", menu_page() == 0);

    /* Channels */
    turn(0, 1);
    turn(2, -1);
    expect("channel 2's volume", "B1 07 7e");
    to_channel(0);
    to_page(1);
    later();
    turn(0, -1);
    turn(1, 1);
    turn(2, 1);
    turn(3, 1);
    expect("NES pulse: duty and decay; no sweep or pan", "B0 46 30, B0 4b 47");
    to_channel(4);
    to_page(1);
    turn(2, 1);
    turn(3, -1);
    turn(1, 20);
    expect("GB pulse: sweep up one, pan left, decay to hold", "B4 4e 46, B4 0a 00, B4 4b 78");
    to_channel(6);
    to_page(1);
    turn(0, 1);
    turn(1, 1);
    expect("GB wave: the next shape, no decay", "B6 46 18");
    to_channel(2);
    to_page(1);
    turn(0, 1);
    turn(1, 1);
    expect("NES triangle: no duty or decay", "");
    to_channel(1);
    to_page(1);
    turn(0, 1);
    expect("NES channel 2 plays nothing in duo mode", "");

    /* The steps line up with the synth's: each value lands in its step */
    to_channel(0);
    to_page(3);
    int bad = 0;
    for (int i = 1; i < 14; i++) {
        turn(3, 1);
        unsigned value = 0;
        sscanf(out, "B0 6b %x", &value);
        bad += (int)(value * 14 / 128) != i;
        out[0] = 0;
    }
    check("every chord lands on its own step", !bad);
    later();

    /* The kit */
    to_page(0);
    turn(3, -1);
    expect("kit volume goes to the kit's channel", "B9 07 7e");
    to_channel(9);
    turn(1, 1);
    turn(2, -2);
    expect("on the kit's channel: no program; volume is the kit's", "B9 07 7d");
    to_page(5);
    turn(3, 2);
    turn(2, -10);
    expect("kit chips, then the kit off", "C9 02, B9 6f 00");
    later();
    v.kit_channel = 0;
    to_page(0);
    turn(3, -1);
    expect("no kit: no kit volume", "");
    v.kit_channel = 10;

    /* Global settings go on the channel being edited */
    to_channel(2);
    to_page(4);
    turn(0, 1);
    turn(1, 2);
    turn(2, 8);
    expect("scale, root, tempo", "B2 6c 11, B2 6d 1a, B2 6e 44");

    /* Everything fits on the screen: every step of every setting, on
     * every kind of channel */
    later();
    static const int CHANNELS[] = {0, 1, 2, 3, 4, 6, 7, 9, 15};
    menu_cut_off = 0;
    uint8_t fb[MENU_FB_SIZE];
    for (size_t c = 0; c < sizeof(CHANNELS) / sizeof(CHANNELS[0]); c++) {
        for (int page = 0; page < menu_pages(); page++) {
            for (int enc = 1; enc < MENU_ENCODERS || (page && enc == MENU_ENCODERS); enc++) {
                int e = enc % MENU_ENCODERS;
                to_channel(CHANNELS[c]);
                to_page(page);
                turn(e, -200);
                for (int i = 0; i < 200; i++) {
                    menu_draw(&v, t, fb);
                    turn(e, 1);
                }
                later();
            }
        }
    }
    v.external_clock = true;
    v.bpm = 300;
    to_page(4);
    menu_draw(&v, t, fb);
    v.external_clock = false;
    v.bpm = 120;
    out[0] = 0;
    check("no value is cut off", menu_cut_off == 0);
    if (menu_cut_off) {
        printf("     %d cut off\n", menu_cut_off);
    }

    if (argc > 1) {
        power_on();
        menu_init(collect, true);
        static const char *const PAGE_NAMES[] = {"1-play", "2-tone", "3-vibrato", "4-arp", "5-scale", "6-chips"};
        v.ch[0].program = 17;
        v.ch[0].instrument = 1;
        v.ch[0].preset = 1;
        v.presets_set = 0x0002;
        v.ch[0].arp = 3;
        v.ch[0].chord = 2;
        v.scale = 2;
        v.root = 9;
        for (int page = 0; page < menu_pages(); page++) {
            to_page(page);
            char name[32];
            snprintf(name, sizeof(name), "nes-%s", PAGE_NAMES[page]);
            write_pbm(argv[1], name);
        }
        to_channel(6);
        to_page(1);
        write_pbm(argv[1], "gb-wave-2-tone");
        to_channel(4);
        to_page(1);
        write_pbm(argv[1], "gb-pulse-2-tone");
        to_page(0);
        v.ch[4].preset = 1;
        menu_hold(&v, 1, t);
        write_pbm(argv[1], "gb-pulse-1-play-save");
        printf("pages written to %s\n", argv[1]);
    }

    if (fails) {
        printf("%d FAILED\n", fails);
        return 1;
    }
    printf("all ok\n");
    return 0;
}
