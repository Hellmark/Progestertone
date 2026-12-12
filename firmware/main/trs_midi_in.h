/* MIDI in on the TRS jack (H11L1 opto) on UART1 at 31250 baud. HRT's
 * trs_midi with the sending side left out. */
#pragma once

#include <stdint.h>
#include "esp_err.h"

/* Gets each message piece as midi_parser gives it: a whole message, a
 * real-time byte, or up to 3 bytes of SysEx. Called from the receive
 * task. */
typedef void (*trs_midi_rx_cb_t)(const uint8_t *bytes, int len, void *arg);

/* Starts receiving on rx_gpio, the opto's output. */
esp_err_t trs_midi_in_init(int rx_gpio, trs_midi_rx_cb_t rx, void *rx_arg);
