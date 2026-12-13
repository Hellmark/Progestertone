/* The native USB port as a device for a computer: USB MIDI in, and the
 * synth's sound as a USB audio input for recording, as on The_SynthNES.
 * Both are class compliant, so no drivers are needed on Windows, macOS,
 * Linux, iPadOS or Android. */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Called once per MIDI message piece from the computer (a whole message,
 * or up to 3 bytes of a SysEx in order). Runs in the USB task, so keep it
 * short: copy the bytes into a queue and return. */
typedef void (*usb_device_midi_cb_t)(const uint8_t *bytes, int len, void *arg);

/* Installs the USB device stack and starts its task on core 0. Call once,
 * and never alongside the USB host: they share the one port. name is what
 * the computer shows for the device, its MIDI port and its sound input. */
esp_err_t usb_device_start(const char *name, usb_device_midi_cb_t cb, void *arg);

/* A computer has the device set up and isn't asleep. */
bool usb_device_connected(void);

/* One sample for the sound input, from the audio task (core 1) only:
 * 24 bits, left-aligned in 32, as chips_render makes them. Cheap enough
 * to call for every sample; dropped when nothing is recording. */
void usb_audio_push(int32_t sample);

#ifdef __cplusplus
}
#endif
