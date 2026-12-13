# Progestertone

An NES (2A03) and Game Boy synth on an ESP32-S3: the NES sound engine of [The_SynthNES](https://github.com/Hellmark/The_SynthNES), a Raspberry Pi Pico synth, and a Game Boy sound engine beside it, with the S3's native USB and Bluetooth LE. The firmware is written: it plays both chips, apart or together, from the TRS MIDI jack, BLE MIDI and USB MIDI through the PCM5102A, with the optional knobs, and its USB port is either a MIDI and sound device for a computer or a host for a keyboard. It builds but hasn't run on a board yet.

## Why the ESP32-S3

Both the original ESP32 and the S3 are fast enough. Each has two 240 MHz cores with floating-point hardware, so the NES sound engine uses a few percent of one core, and the Game Boy engine about a quarter of that again. What decided it is the connections:

| | ESP32 (original) | ESP32-S3 |
|---|---|---|
| USB MIDI and USB sound input to a computer | No: its USB port is only a serial adapter chip | Yes, native USB |
| Keyboard straight into the synth over USB (host) | No | Yes |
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
| Game Boy sound engine, stereo | New: see below |

## Dev board

The ESP32-S3-WROOM-1 N16R8 dev board with two USB-C ports:

| Port | What it is | Use here |
|---|---|---|
| Left (COM) | USB-to-serial bridge | Power, flashing, logs |
| Right (USB) | The S3's native USB | USB MIDI and the sound input to a computer, **or** USB host for a keyboard |

The S3 has one native USB port, so the synth is either a USB device to a computer or a USB host for a keyboard, not both at once. A switch chooses: see [USB](#usb). The TRS jack and BLE MIDI work either way.

## Firmware

ESP-IDF (v6.1), in [`firmware/`](firmware/). The BLE MIDI, the TRS MIDI input and the MIDI parsing come from [HRT](https://github.com/Hellmark/HRT), which already runs them on this dev board. The sound engine is [The_SynthNES](https://github.com/Hellmark/The_SynthNES)'s, copied unchanged into `firmware/main/nes_synth.cpp`, so the two synths sound the same.

| Part | State |
|---|---|
| NES sound engine to the PCM5102A over I2S | Written, builds. Renders the same samples as The_SynthNES on a PC. |
| Game Boy sound engine, mixed with the NES in stereo | Written, builds. Checked on a PC: pitch, shapes, sweep, noise, panning, channel CCs. |
| Arpeggiator (with MIDI clock), chords, scale, sustain pedal, instruments | Written, builds. Checked on a PC: note order and timing, clock sync, macros, and no change to the sound with nothing set. |
| TRS MIDI in (H11L1) | Written, builds |
| BLE MIDI in, advertised as "Progestertone" | Written, builds |
| Knobs (duty, decay, vibrato rate) | Written, builds; off by default |
| USB MIDI and USB sound input, or USB host, with a switch | Written, builds |

### Pins

All on the dev board's left pin row, so the board can keep them together.

| GPIO | Use |
|---|---|
| 4, 5, 6 | Knobs: duty, decay, vibrato rate (ADC1 pins) |
| 15 | DAC BCK |
| 16 | DAC DIN |
| 17 | DAC LCK |
| 18 | MIDI in, from the H11L1's output (1k pull-up to 3.3 V) |
| 8 | USB mode switch to GND: open = device for a computer, closed = host for a keyboard |
| 0 (BOOT) | Opens BLE pairing |
| 48 | The board's RGB LED: BLE status |
| 19, 20 | The native USB port's D− and D+ (fixed, and wired to the right USB-C already) |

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
| Each engine's first channel plays both pulses (duo mode) | On |
| NES engine: first MIDI channel | 1 (0 = off); CC102 changes it while playing |
| Game Boy engine: first MIDI channel | 5 (0 = off); CC103 changes it while playing |
| DAC and MIDI-in pins | As in the table above |
| USB mode switch GPIO | 8; −1 for no switch |
| USB mode with no switch | Device for a computer (only shown when the switch GPIO is −1) |
| USB device name | Progestertone: what the computer calls the synth, its MIDI port and its sound input |
| Read the three knobs | Off: turn it on only when the pots are fitted, as loose pins read noise |
| BLE MIDI name | Progestertone (29 characters at most) |
| BLE MIDI short name | PRGSTRT1 (8 characters at most): the one in the advertisement itself, for scanners that don't ask for the full name |
| Pairing button GPIO | None: BOOT only |
| Status LED GPIO | 48 |
| Log how busy the sound engine keeps core 1 | Off |

### Sound engines and MIDI channels

Two sound chips, each on four MIDI channels:

| MIDI channel | NES engine | MIDI channel | Game Boy engine |
|---|---|---|---|
| 1 | Both pulses, two notes at once (duo mode) | 5 | Both pulses, two notes at once (duo mode) |
| 2 | Nothing in duo mode; Pulse 2 with duo mode off | 6 | The same |
| 3 | Triangle | 7 | Wave |
| 4 | Noise | 8 | Noise |

Two CCs move the engines while playing. They work on any MIDI channel, so a knob on the keyboard can be set to send them:

| CC | Value | Effect |
|---|---|---|
| 102 | 1–13 | The NES engine plays that channel and the next three |
| 103 | 1–13 | The same for the Game Boy engine |
| 102 or 103 | 0 | That engine is off |

Give both engines the same channels and one keyboard plays both chips at once. Moving an engine stops its notes. The synth remembers where the engines are, even with the power off.

The NES engine is The_SynthNES's: the same map, CCs and SysEx master volume. The Game Boy engine is played the same way, with these differences:

| Control | Game Boy engine |
|---|---|
| CC70 | Pulses: duty, 4 steps (12.5, 25, 50, 75 %). Wave: shape, 8 steps (triangle, saw, square, 25 % pulse, sine, organ, 12.5 % pulse, hollow) |
| CC75 | Decay, 8 steps from fast to the top one, which holds the note. The Game Boy's envelope is slower than the NES's: the fastest dies away in about a quarter of a second. |
| CC78 | Sweep, on the pulses: 64 is off, lower makes the pitch fall, higher makes it rise and then cut off, faster the further from 64 |
| CC10 | Pan: left, both, right. The NES engine is always in the middle. |
| Velocity on the wave | Picks the Game Boy's three wave volumes: 100, 50 or 25 % |
| Noise notes | As on the NES: 36–51 long noise ("hiss"), 52–67 short noise ("metallic"), slowest to fastest |
| CC7, CC1/CC77, CC76, pitch bend, CC120/CC123 | As on the NES: volume, vibrato depth, vibrato rate, ±2 semitones, all notes off |

Like a real Game Boy, notes starting and stopping thump a little. Notes below the chip's range (the pulses reach down to C2, the wave to C1) play an octave up, as on the NES engine. The pitch sweep is on both pulses, where the real hardware has it on the first one only. The sound input over USB is mono: the two sides are mixed together.

### Playing: arpeggiator, chords, scale and instruments

A layer for live playing sits between the MIDI inputs and the sound chips. At its power-on settings it passes MIDI straight through, so the synth plays as before until one of these is used. Each CC's range is split evenly into its steps: CC104, with six, is off from 0 to 21, up from 22 to 42, and so on.

On each MIDI channel:

| Control | Effect |
|---|---|
| CC64 (sustain pedal) | Keys let go of keep sounding until the pedal lifts. It also latches the arpeggiator. |
| CC104 | Arpeggiator: off, up, down, up and down, random, in the order played |
| CC105 | Arpeggiator rate: 1/4, 1/8, 1/8 triplet, 1/16 (the power-on setting), 1/16 triplet or 1/32 of the tempo; or 15, 20, 30 or 60 notes a second, tied into one long note that changes pitch, as chip music does it |
| CC106 | Arpeggiator range: 1 to 4 octaves |
| CC107 | A chord on every key: off, major, minor, 7, maj7, m7, sus2, sus4, dim, aug, power (root, fifth, octave), octave, scale triad, scale 7th |
| Program Change | Instrument; see the next table |

On any MIDI channel:

| Control | Effect |
|---|---|
| CC108 | Scale: off, major, minor, harmonic minor, dorian, phrygian, lydian, mixolydian, major pentatonic, minor pentatonic, blues. A key outside the scale plays the nearest note in it, or the lower one when two are equally near. The noise channels are left alone. |
| CC109 | The scale's root: C to B |
| CC110 | Tempo when no MIDI clock comes in: the value plus 60, so 60 to 187 bpm (120 at power-on) |

How these play together:

- Each voice on the chips plays one note at a time. So with the arpeggiator off, a chord plays as the chip chord: its notes one after another, a frame (1/60 s) each. With the arpeggiator on, the chord's notes join the arpeggio.
- The scale chords build the chord from the scale's own notes, so the white keys in C major give C major, D minor, E minor and so on. With no scale chosen they use the major scale on the root.
- An arpeggio starts on the first key at once. At tempo rates each note sounds for 3/4 of its step, and each starts the instrument over. At the fast rates the notes are tied: the instrument carries on through them.
- MIDI clock from a computer, phone or drum machine sets the tempo, and tempo-rate arpeggios step on its beat. Start sends them back to their first note on the next downbeat. If the clock stops, they carry on at its last tempo.
- CC120 or CC123 on a channel stops its arpeggio too, as does unplugging or disconnecting the keyboard or computer.

The instruments are made of macros: short lists of volume, duty, pitch-step and fine-pitch values, one per frame, the way chip-music trackers build instruments.

| Program | Instrument | Sound |
|---|---|---|
| 0 | None | The power-on setting: no macros |
| 1 | Pluck | Falls to a quarter of its volume and holds there; fades out when the key is let go |
| 2 | Soft | Swells in over a quarter of a second; fades out when let go |
| 3 | PWM | The duty sweeps between 12.5 and 50 % and back, over and over |
| 4 | Blip | An octave up for two frames, then the note |
| 5 | Vibrato | Plain for a third of a second, then vibrato |
| 6 | Rise | Slides up two semitones into the note |
| 7 | Tremolo | The volume wavers; fades out when let go |
| 8 | Shapes | On the wave channel, steps through all eight shapes; on the pulses, through the four duties |

Program numbers past 8 choose None. While an instrument that shapes the volume is chosen (Pluck, Soft, Blip, Tremolo), the chip's own decay is held at full and CC75 is kept for later; the same goes for CC70 under PWM and Shapes. Changing the instrument brings back what was set before, or the engine's power-on setting. Vibrato and Rise move the pitch the way the pitch bend does, so the two add together, within the bend's ±2 semitones.

### BLE pairing

The first device to connect pairs. After that, only paired devices get in, unless BOOT is pressed: that opens pairing to a new device for 60 s. The LED shows the state:

| LED | Meaning |
|---|---|
| Slow blue blink | Nothing paired yet: any device can connect |
| Fast blue blink | Pairing is open |
| Steady blue | A device is connected |
| Off | Waiting for a paired device |

If the device disconnects, every note stops.

### USB

The right USB-C port is one of two things, chosen by the switch on GPIO8:

| Switch | The port is | What it does |
|---|---|---|
| Open (or no switch fitted) | A USB device, for a computer, phone or tablet | USB MIDI in, plus the synth's sound as a USB sound input for recording in a DAW, as on The_SynthNES: mono, 24-bit, 48 kHz. Both work without drivers on Windows, macOS, Linux, iPadOS and Android. |
| Closed to GND | A USB host, for a MIDI keyboard | A class-compliant keyboard such as the MPK Mini IV plays the synth directly. Keyboards with a built-in hub work too. |

The synth reads the switch when it starts. Flipping it while it runs stops every note and restarts the synth in the other mode. The TRS jack and BLE MIDI come back with it, though a BLE device has to reconnect. If the computer goes to sleep or is unplugged, or the keyboard is unplugged, every note stops, as for BLE.

Power needs care. As a host, the synth must put 5 V on the port for the keyboard: on the dev board that means bridging the **USB-OTG** pads on its back. As a device, the computer puts its own 5 V on the port, so those pads must then be open, or the board and the computer push 5 V into each other. On a bare dev board, pick one mode and set the pads to match. The board for the case is to switch the keyboard's 5 V with the same switch, so both modes are safe; see below.

### Checking the sound engines

[`tools/engine_check/check.sh`](tools/engine_check/check.sh) builds The_SynthNES's PC simulator and this engine, plays both the same MIDI and checks that the samples are identical. Run it after changing either copy of the engine. It looks for The_SynthNES in the folder next to this one; set `SYNTHNES` to its path if it is elsewhere.

[`tools/gb_check/check.sh`](tools/gb_check/check.sh) checks the Game Boy engine and the layer that runs both chips: pitch, wave shapes, panning, sweep, noise, decay, the channel CCs, and that the NES engine comes through that layer unchanged. Give it a file name (`check.sh tune.wav`) and it also writes a short tune on both chips to listen to; a second name (`check.sh tune.wav tune.mid`) also saves the MIDI the tune was played from.

[`tools/perform_check/check.sh`](tools/perform_check/check.sh) checks the playing layer. First it checks the layer's MIDI against a stand-in for the chips that records what it is sent and when: note order and timing, MIDI clock, the pedal, the scale, chords and instruments. Then it runs the real chips behind the layer, checking that with nothing set the sound is the same, sample for sample, as the chips alone, and that the engines go back to their power-on settings after an instrument. It also has two other uses:

- `check.sh play song.mid song.wav` plays any MIDI file through the whole chain into a WAV, arpeggiator and all, as the synth would play it.
- `check.sh demo tune.wav tune.mid` writes a tune that uses the arpeggiator, chords, the scale and instruments, and its MIDI.

Both tunes are in [`examples/`](examples/), as MIDI files to play into the synth from a DAW or a phone, and as FLAC recordings of how they should sound. Each MIDI file starts by setting the NES engine to channel 1 and the Game Boy engine to channel 5, so the synth needs nothing set beforehand.

| Tune | What plays |
|---|---|
| [`chip-demo`](examples/chip-demo.mid) ([listen](examples/chip-demo.flac)) | Game Boy lead on channel 5, wave bass on 7, noise hats on 8; the NES triangle (3) and pulses (1) join halfway |
| [`arp-demo`](examples/arp-demo.mid) ([listen](examples/arp-demo.flac)) | A minor at 120 bpm. The Game Boy pulses arpeggiate held triads up and down over two octaves (Pluck); the NES pulses play scale-triad chip chords on the offbeats (Pluck); triangle bass; Game Boy noise drums; the second time round, a tune on the wave (Vibrato). It ends on a chip chord with Tremolo, fading as it is let go. |

## Still to decide

- USB power on the board: the mode switch should also switch 5 V to the port in host mode (a two-pole switch, one pole to GPIO8 and one for VBUS), in place of the bridged USB-OTG pads. Either a wire from the pads' port side, or a USB-A socket of its own for the keyboard on GPIO19/20; and where the switch goes on the case.
- The board: 50 × 70 mm for milling, like The_SynthNES's board, with the dev board's antenna kept clear.
