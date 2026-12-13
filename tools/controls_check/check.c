/* PC checks for controls.c: pass-through, knob learn, the settings each
 * key picks, maps per keyboard, the MPK mini IV's ports and the blob kept
 * in flash. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "controls.h"

static uint8_t kit_channel = 10;
uint8_t perform_kit_channel(void) { return kit_channel; }

/* What came out, as text: "B0 46 7f, C0 10" */
static char out[4096];
static void collect(synth_src_t src, const uint8_t *bytes, int len)
{
    (void)src;
    char piece[32];
    int n = snprintf(piece, sizeof(piece), "%s%02X", out[0] ? ", " : "", bytes[0]);
    for (int i = 1; i < len; i++) {
        n += snprintf(piece + n, sizeof(piece) - n, " %02x", bytes[i]);
    }
    strncat(out, piece, sizeof(out) - strlen(out) - 1);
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

static void midi(int port, uint8_t cable, int len, ...)
{
    uint8_t b[3];
    va_list ap;
    va_start(ap, len);
    for (int i = 0; i < len; i++) {
        b[i] = (uint8_t)va_arg(ap, int);
    }
    va_end(ap);
    controls_midi(port, cable, SYNTH_SRC_USB, b, len);
}
static void cc(int port, int ch, int num, int value) { midi(port, 0, 3, 0xB0 | ch, num, value); }
static void key(int port, int note)
{
    midi(port, 0, 3, 0x90, note, 100);
    midi(port, 0, 3, 0x80, note, 0);
}
static void learn(int port, int on) { cc(port, 0, CONTROLS_CC_LEARN, on ? 127 : 0); }

#define TRS  CONTROLS_PORT_TRS
#define BLE  CONTROLS_PORT_BLE
#define HOST CONTROLS_PORT_HOST

int main(void)
{
    controls_init(collect);

    /* Out of the box everything passes as it comes, apart from CC113. */
    midi(TRS, 0, 3, 0x90, 60, 100);
    midi(TRS, 0, 3, 0x80, 60, 0);
    cc(TRS, 2, 70, 33);
    midi(TRS, 0, 2, 0xC1, 5);
    midi(TRS, 0, 3, 0xE0, 0, 64);
    midi(TRS, 0, 1, 0xF8);
    midi(TRS, 0, 3, 0xF0, 0x7E, 0x7F);
    midi(TRS, 0, 3, 0x09, 0x04, 0x01);
    midi(TRS, 0, 2, 0x7F, 0xF7);
    expect("out of the box: passes as it comes",
           "90 3c 64, 80 3c 00, B2 46 21, C1 05, E0 00 40, F8, F0 7e 7f, 09 04 01, 7F f7");
    learn(TRS, 1);
    check("CC113 holds learn", controls_learning());
    learn(TRS, 0);
    check("and lets go", !controls_learning());
    expect("CC113 goes nowhere", "");

    /* Knob first, then the key: CC20 becomes duty (D, note 50). */
    learn(TRS, 1);
    cc(TRS, 0, 20, 90);
    key(TRS, 50);
    learn(TRS, 0);
    expect("nothing plays while learning", "");
    check("a binding marks the maps changed", controls_changed());
    check("once", !controls_changed());
    cc(TRS, 3, 20, 99);
    expect("CC20 now sends CC70 on its channel", "B3 46 63");

    /* Key first, then the knob; and a key's note-off after learn lets go. */
    learn(TRS, 1);
    midi(TRS, 0, 3, 0x90, 52, 90); /* E: decay */
    cc(TRS, 0, 21, 1);
    learn(TRS, 0);
    midi(TRS, 0, 3, 0x80, 52, 0);
    expect("key first works too; its note-off is left out", "");
    cc(TRS, 0, 21, 127);
    expect("CC21 sends CC75", "B0 4b 7f");
    key(TRS, 52);
    expect("the key plays again afterwards", "90 34 64, 80 34 00");

    /* The same key in any octave; a scaled setting. G# from C picks NES channel in the upper octave. */
    learn(TRS, 1);
    cc(TRS, 0, 22, 5);
    key(TRS, 92); /* 92 % 24 = 20: NES channel */
    learn(TRS, 0);
    cc(TRS, 0, 22, 127);
    cc(TRS, 0, 22, 0);
    cc(TRS, 0, 22, 64);
    expect("NES channel spread over 0-13", "B0 66 0d, B0 66 00, B0 66 07");

    /* Instrument or preset: 25 choices, 9-15 skipped, each sent once. */
    learn(TRS, 1);
    cc(TRS, 0, 23, 5);
    key(TRS, 56); /* G# */
    learn(TRS, 0);
    cc(TRS, 1, 23, 0);
    cc(TRS, 1, 23, 2);
    cc(TRS, 1, 23, 40);
    cc(TRS, 1, 23, 47);
    cc(TRS, 1, 23, 127);
    expect("instrument knob: 0, 7, 16, 31, once each", "C1 00, C1 07, C1 10, C1 1f");
    midi(TRS, 0, 2, 0xC1, 3);
    cc(TRS, 1, 23, 127);
    expect("after another program change the knob sends again", "C1 03, C1 1f");

    /* Kit volume goes to the kit's channel, wherever the knob is. */
    learn(TRS, 1);
    cc(TRS, 0, 24, 5);
    key(TRS, 58); /* A# */
    learn(TRS, 0);
    cc(TRS, 4, 24, 77);
    kit_channel = 0;
    cc(TRS, 4, 24, 78);
    kit_channel = 10;
    expect("kit volume: CC7 on channel 10, nothing with no kit", "B9 07 4d");

    /* A pad becomes a learn button. */
    learn(TRS, 1);
    cc(TRS, 0, 30, 127);
    key(TRS, 59); /* B */
    learn(TRS, 0);
    cc(TRS, 0, 30, 127);
    check("CC30 now holds learn", controls_learning());
    cc(TRS, 0, 25, 3);
    key(TRS, 48); /* C: volume */
    cc(TRS, 0, 30, 0);
    cc(TRS, 0, 25, 100);
    expect("and learns", "B0 07 64");

    /* Channel mode messages are never learned or moved. */
    learn(TRS, 1);
    cc(TRS, 0, 123, 0);
    learn(TRS, 0);
    expect("CC123 passes while learning", "B0 7b 00");

    /* B: the knob sends its own CC again. */
    learn(TRS, 1);
    cc(TRS, 0, 20, 1);
    key(TRS, 71);
    learn(TRS, 0);
    cc(TRS, 0, 20, 9);
    expect("CC20 back to itself", "B0 14 09");

    /* Shared map: BLE has what TRS learned. */
    cc(BLE, 0, 21, 5);
    expect("Bluetooth shares the map", "B0 4b 05");

    /* A USB keyboard: the shared map until it learns, then its own. */
    check("a keyboard arrives", controls_port_name(HOST, "SMK-25 MIDI"));
    check("the same name again is no change", !controls_port_name(HOST, "SMK-25 MIDI"));
    cc(HOST, 0, 21, 6);
    expect("a new keyboard uses the shared map", "B0 4b 06");
    check("and has none of its own", !controls_port_own_map(HOST));
    learn(HOST, 1);
    cc(HOST, 0, 21, 1);
    key(HOST, 49); /* C#: pan */
    learn(HOST, 0);
    check("learning gives it its own", controls_port_own_map(HOST));
    cc(HOST, 0, 21, 6);
    cc(HOST, 0, 22, 127);
    cc(TRS, 0, 21, 6);
    expect("its own map, copied from the shared one; the shared one unchanged", "B0 0a 06, B0 66 0d, B0 4b 06");

    /* Unplugged and back: found by name. */
    controls_port_name(HOST, NULL);
    controls_port_name(HOST + 1, "SMK-25 MIDI");
    cc(HOST + 1, 0, 21, 6);
    expect("found again by name in another slot", "B0 0a 06");
    check("own map", controls_port_own_map(HOST + 1));

    /* Forget (A#): back to the shared map. */
    learn(HOST + 1, 1);
    key(HOST + 1, 70);
    learn(HOST + 1, 0);
    check("forget frees its map", !controls_port_own_map(HOST + 1));
    cc(HOST + 1, 0, 21, 6);
    expect("and the shared one is used again", "B0 4b 06");

    /* The MPK mini IV: cable 0 only. */
    controls_port_name(HOST + 2, "MPK mini IV");
    midi(HOST + 2, 0, 3, 0x90, 60, 1);
    midi(HOST + 2, 1, 3, 0x90, 61, 1);
    midi(HOST + 2, 3, 3, 0x90, 62, 1);
    controls_port_name(HOST + 3, "Other Keys");
    midi(HOST + 3, 2, 3, 0x90, 63, 1);
    expect("MPK mini IV: only its first port; others every port", "90 3c 01, 90 3f 01");

    /* Its buttons are not taken as knobs by learn, and still pass. */
    controls_changed();
    learn(HOST + 2, 1);
    cc(HOST + 2, 0, 12, 127);
    cc(HOST + 2, 0, 14, 1);
    key(HOST + 2, 48); /* C: volume */
    learn(HOST + 2, 0);
    check("MPK: a button and the dial learn nothing", !controls_changed());
    cc(HOST + 2, 0, 12, 127);
    cc(HOST + 2, 0, 14, 127);
    expect("and pass as before", "B0 0c 7f, B0 0e 7f");
    learn(HOST + 2, 1);
    cc(HOST + 2, 0, 26, 3);
    key(HOST + 2, 48);
    learn(HOST + 2, 0);
    cc(HOST + 2, 0, 26, 100);
    expect("but its knobs learn", "B0 07 64");
    learn(HOST + 3, 1);
    cc(HOST + 3, 0, 12, 3);
    key(HOST + 3, 48);
    learn(HOST + 3, 0);
    cc(HOST + 3, 0, 12, 100);
    expect("other keyboards learn CC12 as a knob", "B0 07 64");

    /* The blob, saved and loaded again. */
    size_t size;
    const void *b = controls_blob(&size);
    static uint8_t saved[4096];
    memcpy(saved, b, size);
    controls_init(collect);
    cc(TRS, 0, 21, 6);
    expect("a fresh start knows nothing", "B0 15 06");
    check("a short blob is turned down", !controls_load(saved, size - 1));
    check("the saved blob loads", controls_load(saved, size));
    controls_port_name(HOST, "SMK-25 MIDI");
    cc(TRS, 0, 21, 6);
    cc(TRS, 0, 30, 127);
    cc(TRS, 0, 30, 0);
    expect("shared map back (CC30 is learn again)", "B0 4b 06");
    uint8_t bad[4096];
    memcpy(bad, saved, size);
    bad[size - 1] = 0xEE;
    check("a blob with a setting out of range is turned down", !controls_load(bad, size));

    /* More keyboards than room: the one learned into longest ago goes. */
    const char *names[] = {"K1", "K2", "K3", "K4", "K5"};
    for (int i = 0; i < 5; i++) {
        controls_port_name(HOST, names[i]);
        learn(HOST, 1);
        cc(HOST, 0, 40, 1);
        key(HOST, 50);
        learn(HOST, 0);
    }
    controls_port_name(HOST, "K1");
    check("K1, the oldest, made room", !controls_port_own_map(HOST));
    controls_port_name(HOST, "K2");
    check("K2 kept", controls_port_own_map(HOST));
    controls_port_name(HOST, "K5");
    check("K5 kept", controls_port_own_map(HOST));
    out[0] = 0;

    check("key names", strcmp(controls_key_name(48), "volume") == 0 && strcmp(controls_key_name(71), "its own CC") == 0 &&
                           strcmp(controls_key_name(93), "Game Boy channel") == 0 &&
                           strcmp(controls_key_name(46), "forget this keyboard's knobs") == 0);

    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails != 0;
}
