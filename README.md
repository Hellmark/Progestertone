# Progestertone

An NES (2A03) synth on an ESP32-S3: the sound engine of [The_SynthNES](https://github.com/Hellmark/The_SynthNES), a Raspberry Pi Pico synth, with the S3's native USB and Bluetooth LE. The first firmware is written: it plays from the TRS MIDI jack and BLE MIDI through the PCM5102A, with the optional knobs. It builds but hasn't run on a board yet. USB comes next.

## Why the ESP32-S3

Both the original ESP32 and the S3 are fast enough. Each has two 240 MHz cores with floating-point hardware, so the NES sound engine uses a few percent of one core. What decided it is the connections:

| | ESP32 (original) | ESP32-S3 |
|---|---|---|
| USB MIDI and USB sound input to a computer | No: its USB port is only a serial adapter chip | Yes, native USB |
| Keyboard straight into the synth over USB (host) | No | Yes, as in HRT |
| Bluetooth headphones | Yes | No: it has Bluetooth LE only, and headphones need Classic Bluetooth (A2DP) |
| BLE MIDI | Yes | Yes |

USB matters more for a synth than Bluetooth headphones, so the S3 it is.

## Compared with The_SynthNES

| Feature | Progestertone |
|---|---|
| NES sound engine, MIDI map, CC and SysEx volume | Same |
| MIDI in on the TRS jack (H11L1) | Same circuit |
| PCM5102A DAC board | Same |
| USB MIDI and USB sound input | Yes |
| BLE MIDI | Yes |
| Bluetooth headphones | No |
| USB host for a keyboard such as the MPK Mini IV | New: see below |

## Dev board

The ESP32-S3-WROOM-1 N16R8 dev board with two USB-C ports, the one HRT uses:

| Port | What it is | Use here |
|---|---|---|
| Left (COM) | USB-to-serial bridge | Power, flashing, logs |
| Right (USB) | The S3's native USB | USB MIDI and the sound input to a computer, **or** USB host for a keyboard |

The S3 has one native USB port, so the synth is either a USB device to a computer or a USB host for a keyboard, not both at once. It will do both, chosen with a switch. The TRS jack and BLE MIDI work either way.

## Firmware

ESP-IDF (v6.1), in [`firmware/`](firmware/). The BLE MIDI, the TRS MIDI input and the MIDI parsing come from HRT, which already runs them on this dev board. The sound engine is The_SynthNES's, copied unchanged into `firmware/main/nes_synth.cpp`, so the two synths sound the same.

| Part | State |
|---|---|
| NES sound engine to the PCM5102A over I2S | Written, builds. Renders the same samples as The_SynthNES on a PC. |
| TRS MIDI in (H11L1) | Written, builds |
| BLE MIDI in, advertised as "Progestertone" | Written, builds |
| Knobs (duty, decay, vibrato rate) | Written, builds; off by default |
| USB MIDI and USB sound input, or USB host, with a switch | Not started |

### Pins

All on the dev board's left pin row, so the board can keep them together.

| GPIO | Use |
|---|---|
| 4, 5, 6 | Knobs: duty, decay, vibrato rate (ADC1 pins) |
| 15 | DAC BCK |
| 16 | DAC DIN |
| 17 | DAC LCK |
| 18 | MIDI in, from the H11L1's output (1k pull-up to 3.3 V) |
| 0 (BOOT) | Opens BLE pairing |
| 48 | The board's RGB LED: BLE status |

The DAC board's SCK goes to GND and its VIN to 5 V, as on The_SynthNES. Every pin can be changed in the settings menu.

### Building and flashing

```
. ~/esp/esp-idf/export.sh
cd firmware
idf.py build
idf.py -p PORT flash monitor
```

PORT is the left USB-C port (COM), usually `/dev/ttyUSB0` or `/dev/ttyACM0` on Linux. Settings live in `idf.py menuconfig` under "Progestertone":

| Setting | Default |
|---|---|
| MIDI channel 1 plays both pulses (duo mode) | On |
| DAC and MIDI-in pins | As in the table above |
| Read the three knobs | Off: turn it on only when the pots are fitted, as loose pins read noise |
| BLE MIDI name | Progestertone (29 characters at most) |
| BLE MIDI short name | PRGSTRT1 (8 characters at most): the one in the advertisement itself, for scanners that don't ask for the full name |
| Pairing button GPIO | None: BOOT only |
| Status LED GPIO | 48 |
| Log how busy the sound engine keeps core 1 | Off |

### BLE pairing

This works as on HRT. The first device to connect pairs. After that, only paired devices get in, unless BOOT is pressed: that opens pairing to a new device for 60 s. The LED shows the state:

| LED | Meaning |
|---|---|
| Slow blue blink | Nothing paired yet: any device can connect |
| Fast blue blink | Pairing is open |
| Steady blue | A device is connected |
| Off | Waiting for a paired device |

If the device disconnects, every note stops.

### Checking the sound engine

[`tools/engine_check/check.sh`](tools/engine_check/check.sh) builds The_SynthNES's PC simulator and this engine, plays both the same MIDI and checks that the samples are identical. Run it after changing either copy of the engine. It looks for The_SynthNES in the folder next to this one; set `SYNTHNES` to its path if it is elsewhere.

## Still to decide

- USB: what the device/host switch is (a physical switch, a setting, or both) and where it goes.
- The board: 50 × 70 mm for milling, like The_SynthNES's board, with the dev board's antenna kept clear.
