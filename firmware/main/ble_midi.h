/* BLE MIDI peripheral (NimBLE): advertises the BLE-MIDI service and
 * swaps MIDI both ways with one connected central (computer, phone,
 * tablet, WIDI dongle).
 *
 * Pairing: with nothing bonded, any central can connect and pair. Once
 * something is bonded, only bonded centrals get in, unless the pairing
 * window is open (ble_midi_open_pairing). A central that hasn't shown
 * it is bonded within 10 s is disconnected, so it can't hold the one
 * connection. */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

/* Called once per incoming message piece (see ble_midi_dec.h), in the
 * NimBLE host task: keep it short. */
typedef void (*ble_midi_rx_cb_t)(const uint8_t *bytes, int len, void *arg);

/* Starts the Bluetooth stack and advertises. short_name (8 characters at
 * most) goes in the advertisement beside the MIDI service UUID; name (29 at
 * most) goes in the scan response and is the device name once connected.
 * Give the same string twice for a name of 8 characters or fewer. Needs NVS
 * initialized first (bonds are stored there). */
esp_err_t ble_midi_init(const char *name, const char *short_name, ble_midi_rx_cb_t rx, void *rx_arg);

/* Adds one message piece to the packet being built. Does nothing when no
 * central is listening. Call from one task only (the router). */
void ble_midi_send(const uint8_t *bytes, int len);

/* Sends the packet being built. The router calls this when its queue is
 * empty, so messages that arrive together go out together. */
void ble_midi_flush(void);

/* Opens the pairing window for seconds; opening it again restarts it.
 * Any task. */
void ble_midi_open_pairing(int seconds);

/* Forgets every bonded central and drops the connection. Any task. */
void ble_midi_forget_all(void);

typedef struct {
    bool pairing;   /* the pairing window is open */
    bool connected; /* a central is connected and allowed in */
    bool bonded;    /* at least one central is bonded */
} ble_midi_status_t;

/* For the status LED. Any task. */
ble_midi_status_t ble_midi_status(void);
