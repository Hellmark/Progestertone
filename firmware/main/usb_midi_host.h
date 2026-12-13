/* USB MIDI host: finds class-compliant MIDI devices on the ESP32-S3's
 * USB OTG port (directly or behind a hub), hands their messages on, and
 * sends MIDI to the ones that take it (key lights, built-in sounds). */
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"

#define USB_MIDI_HOST_MAX_DEVICES 4

/* Called once per MIDI message piece: a whole channel or system message,
 * or one piece of a SysEx (up to 3 bytes, in order). slot: which device
 * (0 to USB_MIDI_HOST_MAX_DEVICES - 1), cable: which of its MIDI ports.
 * Runs in the USB client task, so keep it short: copy the bytes into a
 * queue and return. */
typedef void (*usb_midi_host_rx_cb_t)(int slot, uint8_t cable, const uint8_t *bytes, int len, void *arg);

/* Installs the USB host library and starts the two tasks that run it.
 * Call once. */
esp_err_t usb_midi_host_start(usb_midi_host_rx_cb_t cb, void *arg);

/* Sends USB-MIDI packets (4 bytes each) to every connected device that
 * takes MIDI in. Never blocks: packets wait in a small buffer while a
 * transfer is under way, and are dropped (and counted) if it fills up.
 * Safe to call from any one task. */
void usb_midi_host_send(const uint8_t *packets, int num_packets);

/* How many MIDI devices are plugged in and open. Safe to call from any
 * task; a drop means one went away, maybe leaving notes playing. */
int usb_midi_host_devices(void);

/* The USB product name of the MIDI device in slot ("" if it gives none).
 * Returns false when no MIDI device is open there. Safe to call from any
 * task. */
bool usb_midi_host_product(int slot, char *name, int size);
