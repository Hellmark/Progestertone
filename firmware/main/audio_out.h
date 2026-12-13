/* Sound out to the PCM5102A DAC board over I2S: 48 kHz, 32-bit stereo
 * frames (the same mono sample on both sides), no MCLK (the board's SCK
 * goes to GND, so the DAC makes its own clock from BCK). */
#pragma once

#include "esp_err.h"

/* Starts the I2S channel and the audio task, which has core 1 to itself
 * and does nothing but call chips_render and send what it makes (to the
 * DAC in stereo, and to the USB sound input in mono). Call after
 * chips_init. */
esp_err_t audio_out_start(int bck_gpio, int lck_gpio, int din_gpio);
