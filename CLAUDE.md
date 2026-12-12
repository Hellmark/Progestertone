# Progestertone — project context

An NES 2A03 synth on an ESP32-S3, the sibling of ~/Code/The_SynthNES (the Raspberry Pi Pico version). It started as an
`esp32s3/` folder in that repo and became its own project on 2026-12-12. Same sound engine, MIDI map, DAC board
(GY-PCM5102) and TRS MIDI input circuit; different framework, MIDI plumbing, USB and board.

## Layout
- `firmware/` — ESP-IDF v6.1 project (`. ~/esp/esp-idf/export.sh`, then `idf.py build` in `firmware/`).
- `tools/engine_check/` — `check.sh` renders The_SynthNES's simulator sequences through both engines and checks the
  samples are bit-identical. Needs The_SynthNES next to this repo (or `SYNTHNES=<path>`).

## Firmware
- Dev board as HRT: ESP32-S3-WROOM-1 N16R8, left USB-C = UART bridge (flash, log), right USB-C = native USB. GPIO35-37
  are PSRAM.
- Taken from ~/Code/HRT: `components/midi_core` (unchanged copy), `main/ble_midi.c` (NimBLE peripheral, bonding, pairing
  window; only "HRT" in text changed), `main/panel.c` (BOOT/pair button + WS2812 LED), `main/trs_midi_in.c` (HRT's
  `trs_midi.c`, receive only), `main/usb_midi_host.c` (plus `usb_midi_host_devices()`, a count the MIDI task watches
  for unplugs). A bug found in those is likely in HRT too.
- `main/usb_device.c`: esp_tinyusb 3.x device with our own descriptors (VID 0x303A, PID 0x4008, IAD/MISC class):
  TinyUSB's MIDI class plus The_SynthNES's UAC1 sound input (`usb_audio.cpp`) ported as an app class driver
  (`usbd_app_driver_get_cb`), descriptor byte for byte. The audio task pushes every sample into an SPSC ring; the
  TinyUSB task (core 0, priority 15) sends 47/48/49 samples per frame. A sound-input bug is likely in The_SynthNES too.
- USB mode: GPIO8 switch to GND (pull-up; open = device, closed = host), read once at boot; the MIDI task restarts the
  chip when it has sat in the other place 100 ms. Switch GPIO -1 = fixed mode from a menuconfig choice. Device and host
  stacks are both linked; only one is installed. Console is UART0 only (secondary console off).
- `main/nes_synth.cpp` is The_SynthNES's engine copied unchanged (DSP, voice allocation, CC map); only the MIDI entry
  changed: it takes midi_parser pieces (whole messages, SysEx in 3-byte pieces) with SysEx state per source, and duo mode
  is a runtime setting. Run `tools/engine_check/check.sh` after touching either copy, and fix sound bugs in both.
- Tasks: audio on core 1 alone (priority 20, 64-frame blocks, 4 DMA buffers, I2S 32-bit Philips, no MCLK). MIDI task on
  core 0: one queue fed by the TRS and BLE callbacks, so the synth's settings have one writer; it also polls the knobs and
  the BLE connection every 5 ms (BLE drop = all notes off). NimBLE pinned to core 0. FreeRTOS at 1000 Hz.
- Settings in `idf.py menuconfig` under "Progestertone" (`CONFIG_PROGESTERTONE_*`). Pins (defaults, all on the dev board's
  left row): knobs GPIO4/5/6 (ADC1), I2S BCK 15 / DIN 16 / LCK 17, MIDI in 18, USB switch 8, BOOT = pairing, LED 48.
- BLE names (user's choice): short name "PRGSTRT1" in the advertisement (flags 3 + 128-bit UUID 18 + name 10 = all
  31 bytes, so 8 chars max, marked as shortened), full name "Progestertone" in the scan response (29 chars max) and as
  the GAP device name. `ble_midi_init(name, short_name, ...)`; same string twice = complete name, no scan response.
- Builds with no warnings (switch and fixed-host configs both checked); not run on hardware.

## Decisions
- ESP32-S3 over the original ESP32: native USB (USB MIDI, USB sound input, USB host) beats Classic Bluetooth headphones.
- USB: both device (USB MIDI + USB Audio Class sound input, as The_SynthNES) and host (keyboard such as the MPK Mini IV
  straight in, HRT's `usb_midi_host.c`), chosen with a switch: one native port, so never both at once. Switch read at
  boot; flipping it restarts (simpler and safer than tearing one USB stack down for the other).
- USB power is unsolved on the bare dev board: host needs the USB-OTG pads bridged (5 V out), device needs them open.
  The carrier board should switch VBUS with a second pole of the mode switch.

## Next
1. Hardware bring-up: USB device (MIDI + sound input in a DAW) and host (MPK Mini IV), BLE, TRS.
2. A 50 x 70 mm board for milling (rules as The_SynthNES's board), dev board antenna kept clear; then a case.
