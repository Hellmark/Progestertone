/* The three optional pots (duty, decay, vibrato rate) on ADC1. A knob
 * only takes over from MIDI CC once it is actually turned. */
#pragma once

#include "esp_err.h"

/* gpios: one per knob in nes_synth.h's order; each must be an ADC1 pin
 * (GPIO1-10). Reads where each knob sits now, so nothing jumps at power-on. */
esp_err_t knobs_init(const int gpios[3]);

/* Reads the knobs and passes any that moved to synth_knob. Call every
 * 5 ms or so, from the task that handles MIDI. */
void knobs_poll(void);
