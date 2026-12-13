/* The keyboard's own controls: what each knob, fader, pad and pedal on a
 * keyboard does to the synth. Every MIDI message from a player passes
 * through here on its way to perform.
 *
 * Out of the box a CC does what the synth's MIDI map says, and CC113 is
 * the learn button. Knob learn ties any CC to any setting: hold the learn
 * button, turn a knob and press the key for the setting (either order).
 * The key counts by its place in two octaves from a C (note % 24):
 *   C  volume (CC7)           C# pan (CC10)          D  duty or wave (CC70)
 *   D# sweep (CC78)           E  decay (CC75)        F  vibrato depth (CC1)
 *   F# vibrato rate (CC76)    G  sustain (CC64)      G# instrument or preset
 *   A  save preset (CC112)    A# kit volume          B  learn
 *   C  arpeggiator (CC104)    C# arp rate (CC105)    D  arp octaves (CC106)
 *   D# chord (CC107)          E  scale (CC108)       F  root (CC109)
 *   F# tempo (CC110)          G  kit channel (CC111) G# NES channel (CC102)
 *   A  Game Boy channel (CC103)
 *   A# forget: this keyboard's knobs go back to how they were out of the box
 *   B  the knob sends its own CC again
 * Keys pressed while learning don't play. Each binding is saved at once.
 *
 * A keyboard plugged straight into the synth (USB host) keeps a map of its
 * own, found again by its USB product name; everything else (TRS,
 * Bluetooth, a computer) shares one. Some keyboards are known by name:
 * the MPK mini IV sends its DAW and transport buttons on USB ports of their
 * own, which are left out.
 *
 * Runs in the MIDI task only. Plain C with no ESP-IDF dependency. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "nes_synth.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CONTROLS_CC_LEARN    113
#define CONTROLS_HOST_PORTS  4  /* keyboards on the USB host at once */
#define CONTROLS_KEYBOARDS   4  /* keyboards with a map of their own, kept in flash */
#define CONTROLS_NAME_LEN    32 /* a product name, with its terminating 0 */

/* Where a message came in. A USB host keyboard is CONTROLS_PORT_HOST plus
 * its slot. */
enum {
    CONTROLS_PORT_TRS,
    CONTROLS_PORT_BLE,
    CONTROLS_PORT_USB, /* a computer, with the native port as a USB device */
    CONTROLS_PORT_HOST,
    CONTROLS_PORTS = CONTROLS_PORT_HOST + CONTROLS_HOST_PORTS
};

/* Where the messages go on to (perform_midi, retried until taken). */
typedef void (*controls_out_t)(synth_src_t src, const uint8_t *bytes, int len);

/* Every map as out of the box. */
void controls_init(controls_out_t out);

/* The maps as kept in flash. A blob that doesn't check out is ignored
 * (returns false) and the maps stay as they are. */
bool controls_load(const void *blob, size_t size);
const void *controls_blob(size_t *size);

/* A map has changed since the last call: keep the blob. */
bool controls_changed(void);

/* What is plugged into a USB host slot: its product name, or NULL when
 * nothing is. Returns true when that changed. */
bool controls_port_name(int port, const char *name);

/* Whether the keyboard on port has a map of its own. */
bool controls_port_own_map(int port);

/* One message piece as midi_parser gives it. cable: the USB-MIDI cable
 * (port) it came on, 0 elsewhere. */
void controls_midi(int port, uint8_t cable, synth_src_t src, const uint8_t *bytes, int len);

/* The learn button is held. */
bool controls_learning(void);

/* The setting a key picks while learning, for a display or the docs. */
const char *controls_key_name(int note);

#ifdef __cplusplus
}
#endif
