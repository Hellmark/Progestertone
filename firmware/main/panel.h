/* The front panel: pairing button (plus BOOT) and the status LED. */
#pragma once

#include "esp_err.h"

/* Starts the panel task. Call after ble_midi_init. */
esp_err_t panel_start(void);

/* A short green flash on the LED: something was saved. Any task. */
void panel_flash_saved(void);
