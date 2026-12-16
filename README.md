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

The [main board](hardware/main_board/README.md) holds the dev board and everything that connects to the outside: the TRS MIDI in jack, the DAC board, a USB-A socket for a keyboard and the mode switch's headers, and the panel's headers. It is drawn for milling on a 100 × 70 mm blank.

The [case](hardware/case/README.md), a first draft, is 3D printed and styled after a 1970s video terminal, with the screen in its face and the encoders on its keyboard deck.

## Firmware

ESP-IDF (v6.1), in [`firmware/`](firmware/). How the code fits together, the design decisions and the plan are in [`docs/development.md`](docs/development.md). The BLE MIDI, the TRS MIDI input and the MIDI parsing come from [HRT](https://github.com/Hellmark/HRT), which already runs them on this dev board. The sound engine is [The_SynthNES](https://github.com/Hellmark/The_SynthNES)'s, copied unchanged into `firmware/main/nes_synth.cpp`, so the two synths sound the same.

| Part | State |
|---|---|
| NES sound engine to the PCM5102A over I2S | Written, builds. Renders the same samples as The_SynthNES on a PC. |
| Game Boy sound engine, mixed with the NES in stereo | Written, builds. Checked on a PC: pitch, shapes, sweep, noise, panning, channel CCs. |
| Arpeggiator (with MIDI clock), chords, scale, sustain pedal, instruments | Written, builds. Checked on a PC: note order and timing, clock sync, macros, and no change to the sound with nothing set. |
| Drum and sound-effect kit, presets kept in flash | Written, builds. Checked on a PC: what each hit plays and when, the chips' voices given back afterwards, presets saved and recalled. |
| Keyboard controls: knob learn, a map for each keyboard | Written, builds. Checked on a PC: learning, the settings each key picks, maps per keyboard, saving. |
| TRS MIDI in (H11L1) | Written, builds |
| BLE MIDI in, advertised as "Progestertone" | Runs on the board: pairs with a Linux computer, and notes sent over Bluetooth play in tune with no dropouts. |
| Knobs (duty, decay, vibrato rate) | Written, builds; off by default |
| Panel board: a screen and four push encoders, with pages of settings | Written, builds; off by default. Checked on a PC: what each encoder sends, saving a preset, and that every value fits on the screen. Its headers are on the main board. |
| USB MIDI and USB sound input, or USB host, with a switch | USB device runs on the board: it shows up as "Progestertone", a MIDI port and a 48 kHz mono sound input; notes sent to it come back in tune with no dropouts. USB host not run yet. |

### Pins

The synth's own pins are all on the dev board's left row, so the board can keep them together. The panel board's are on both rows.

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
| 1, 2 | Panel board: the screen. OLED: SDA and SCL (marked SCK on some modules). ST7789: DIN and CLK |
| 21 | Panel board, ST7789 only: DC. The main board ties its CS low and its RST to 3.3 V. |
| 9, 10, 11 | Panel board: encoder 1 (top left): A (CLK), B (DT), push (SW) |
| 12, 13, 14 | Panel board: encoder 2 (top right) |
| 42, 41, 40 | Panel board: encoder 3 (bottom left) |
| 39, 38, 47 | Panel board: encoder 4 (bottom right) |

The DAC board's SCK goes to GND and its VIN to 5 V, as on The_SynthNES. Every pin can be changed in the settings menu.

### Building and flashing

```
. ~/esp/esp-idf/export.sh
cd firmware
idf.py build
idf.py -p PORT flash monitor
```

PORT is the left USB-C port (COM), usually `/dev/ttyUSB0` or `/dev/ttyACM0` on Linux. The right port also flashes while it shows up as "USB JTAG/serial" (a blank board, or one in download mode), but `idf.py flash` then leaves the board waiting in download mode: start it with `python -m esptool --chip esp32s3 -p PORT --after watchdog-reset read-mac`, or unplug it and plug it back in. Settings live in `idf.py menuconfig` under "Progestertone":

| Setting | Default |
|---|---|
| Each engine's first channel plays both pulses (duo mode) | On |
| NES engine: first MIDI channel | 1 (0 = off); CC102 changes it while playing |
| Game Boy engine: first MIDI channel | 5 (0 = off); CC103 changes it while playing |
| Drum and sound-effect kit: MIDI channel | 10 (0 = none); CC111 changes it while playing |
| DAC and MIDI-in pins | As in the table above |
| USB mode switch GPIO | 8; −1 for no switch |
| USB mode with no switch | Device for a computer (only shown when the switch GPIO is −1) |
| USB device name | Progestertone: what the computer calls the synth, its MIDI port and its sound input |
| Read the three knobs | Off: turn it on only when the pots are fitted, as loose pins read noise |
| Panel board: screen and encoders | Off: turn it on when the board is fitted. Then: which screen (SSD1306 OLED), its pins, how many encoders (4), and steps per click (4, for the usual EC11) |
| Panel board, OLED | I2C address 0x3C, picture upside down off (turn it on for the wedge case) |
| Panel board, ST7789 | Size 172 × 320 with an offset of 34, CS and RST tied on the board (−1), SPI mode 3 at 20 MHz, colors inverted (right for most of these), text amber (0xFFB000) on black, picture upside down off, red and blue swapped off, backlight on 3.3 V (or a GPIO) |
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

A layer for live playing sits between the MIDI inputs and the sound chips. At its power-on settings it passes MIDI straight through, so the synth plays as before until one of these is used; the one exception is channel 10, which plays the [drum and sound-effect kit](#drums-and-sound-effects). Each CC's range is split evenly into its steps: CC104, with six, is off from 0 to 21, up from 22 to 42, and so on.

On each MIDI channel:

| Control | Effect |
|---|---|
| CC64 (sustain pedal) | Keys let go of keep sounding until the pedal lifts. It also latches the arpeggiator. |
| CC104 | Arpeggiator: off, up, down, up and down, random, in the order played |
| CC105 | Arpeggiator rate: 1/4, 1/8, 1/8 triplet, 1/16 (the power-on setting), 1/16 triplet or 1/32 of the tempo; or 15, 20, 30 or 60 notes a second, tied into one long note that changes pitch, as chip music does it |
| CC106 | Arpeggiator range: 1 to 4 octaves |
| CC107 | A chord on every key: off, major, minor, 7, maj7, m7, sus2, sus4, dim, aug, power (root, fifth, octave), octave, scale triad, scale 7th |
| Program Change | 0–8: instrument, see the table below. 16–31: a [preset](#presets). |
| CC112 | Saves the channel's settings into its preset |

On any MIDI channel:

| Control | Effect |
|---|---|
| CC108 | Scale: off, major, minor, harmonic minor, dorian, phrygian, lydian, mixolydian, major pentatonic, minor pentatonic, blues. A key outside the scale plays the nearest note in it, or the lower one when two are equally near. The noise channels are left alone. |
| CC109 | The scale's root: C to B |
| CC110 | Tempo when no MIDI clock comes in: the value plus 60, so 60 to 187 bpm (120 at power-on) |
| CC111 | The kit's channel: 1 to 16, or 0 for no kit. The synth remembers it, even with the power off. |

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

Programs 9 to 15, and past 31, choose None. While an instrument that shapes the volume is chosen (Pluck, Soft, Blip, Tremolo), the chip's own decay is held at full and CC75 is kept for later; the same goes for CC70 under PWM and Shapes. Changing the instrument brings back what was set before, or the engine's power-on setting. Vibrato and Rise move the pitch the way the pitch bend does, so the two add together, within the bend's ±2 semitones.

### Drums and sound effects

Channel 10 is a kit of drums and sound effects, as in General MIDI, so the pads of most keyboards play it as they come. Each hit plays to its end, whatever the key does afterward, and harder hits play louder.

| Keys | Plays |
|---|---|
| 35–59 | Drums, on the General MIDI drum map (table below) |
| Below 35 | The same drums from two octaves up: 24 plays the tom on 48, 12 the kick on 36 |
| 60–71 | Sound effects: coin, jump, laser, power up, fanfare, hurt, explosion, shoot, blip, boing, alarm, warp |
| 72 and up | The same effects an octave higher from 72, two octaves higher from 84 |

| Key | Drum | Key | Drum |
|---|---|---|---|
| 35, 36 | Kick | 48 | High-mid tom |
| 37 | Rim | 49 | Crash |
| 38 | Snare | 50 | High tom |
| 39 | Clap | 51 | Ride |
| 40 | Snare 2 | 52 | China |
| 41 | Low floor tom | 53 | Ride bell |
| 42 | Closed hat | 54 | Tambourine |
| 43 | Floor tom | 55 | Splash |
| 44 | Pedal hat | 56 | Cowbell |
| 45 | Low tom | 57 | Crash 2 |
| 46 | Open hat | 58 | Vibraslap |
| 47 | Mid tom | 59 | Ride 2 |

On the kit's channel:

| Control | Effect |
|---|---|
| Program Change | Which chip plays the kit. 0: both drums and effects on the NES (the power-on setting); 1: both on the Game Boy; 2: drums on the NES, effects on the Game Boy; 3: the other way round |
| CC7 | The kit's volume |
| CC120 or CC123 | Stops every sound of the kit |
| CC108–111, CC102, CC103 | As on any other channel |

How the kit shares the chips:

- Like a game's sound driver, the kit plays on the chip's own voices. Drums use the triangle (NES) or the wave (Game Boy) and the noise; effects use the pulses (pulse 2 with duo mode off), and a few use the noise or the triangle. While a sound plays, the voice plays nothing else. Whatever was held on that channel stops, and comes back with its settings when the sound ends.
- So NES drums cut into an NES bass line for a moment, as they do in NES games. To keep a bass line whole, play the drums on the other chip.
- A new hit cuts short what the kit was playing on the same voice: a closed hat cuts an open one. The small extra parts, a kick's click of noise and a snare's thump on the triangle, play only on a voice the kit isn't using, so a kick doesn't cut a crash short.
- A chip that is switched off (CC102 or CC103 at 0) plays no kit sounds. Two chips on the same channels both play them.
- CC111 moves the kit to another channel, or turns it off with 0. Channel 10 is then an ordinary channel again.

### Presets

Programs 16 to 31, on any channel except the kit's, are 16 presets of your own, kept in flash. A preset holds the channel's instrument, the arpeggiator's mode, rate and range, the chord, and the channel's volume (CC7), vibrato depth and rate (CC1, CC76), pan (CC10), duty or wave shape (CC70), decay (CC75) and sweep (CC78). Any preset can be recalled on any channel.

| To | Do this |
|---|---|
| Save a sound | Set it up, choose a preset nothing is saved in yet (the sound stays as it is), then send CC112 at 64 or more. The LED flashes green. |
| Change a saved preset | Choose it, change anything, including the instrument, and send CC112 again |
| Play a preset | Send its Program Change on any channel |

- A pad set to send CC112 while pressed works as a save button: each press saves once.
- CC112 does nothing until a preset has been chosen on that channel since the synth was turned on.
- Program numbers here count from 0. Keyboards that count from 1 show presets 16 to 31 as 17 to 32.
- The scale, the tempo and the kit aren't part of a preset. The rest of the playing settings go back to their power-on values when the power goes off. The engines' and the kit's channels are remembered.

### Keyboard controls and knob learn

Out of the box, a keyboard's knobs, faders and pads do what their CCs mean in the tables above: a knob sending CC70 changes the duty, one sending CC75 the decay. Knob learn makes any knob, fader, pad or pedal move any setting, whatever it sends, with no editor software.

| To | Do this |
|---|---|
| Learn a knob | Hold the learn button, turn the knob, press the key for the setting (below), let go of learn. The knob and the key can come in either order. The LED is yellow while learn is held, and flashes green as each knob is saved. |
| Learn several | Keep learn held: turn a knob, press a key, turn the next knob, press its key, and so on |
| Undo one | Learn it to the top B of the two octaves: the knob sends its own CC again |
| Undo them all | Hold learn and press A# in the upper octave: that keyboard's knobs go back to how they were out of the box |

The learn button is CC113: set a pad to send CC113 while pressed (momentary, not toggle). It can be learned onto another pad or button too, with the B in the lower octave. Keys pressed while learn is held only pick a setting; they don't play.

The key picks the setting by its place in two octaves, counted from any C whose MIDI note is a multiple of 24 (C1, C3, C5; on a 25-key keyboard at its normal octave, the lowest C):

| Key | Lower octave | Upper octave |
|---|---|---|
| C | Volume (CC7) | Arpeggiator (CC104) |
| C# | Pan (CC10) | Arpeggiator rate (CC105) |
| D | Duty, or the wave's shape (CC70) | Arpeggiator octaves (CC106) |
| D# | Sweep (CC78) | Chord (CC107) |
| E | Decay (CC75) | Scale (CC108) |
| F | Vibrato depth (CC1) | Scale root (CC109) |
| F# | Vibrato rate (CC76) | Tempo (CC110) |
| G | Sustain (CC64) | Kit channel (CC111) |
| G# | Instrument or preset | NES channel (CC102) |
| A | Save preset (CC112) | Game Boy channel (CC103) |
| A# | Kit volume | Forget this keyboard's knobs |
| B | Learn | The knob's own CC |

- A knob learned to a setting changes it on the channel the knob sends on, as the setting's own CC would. Kit volume goes to the kit's channel wherever the knob is, so the drums can be turned down while playing the chips.
- Instrument or preset: turning the knob steps through the 9 instruments and then the 16 presets, skipping the programs in between that choose nothing.
- The channel settings (kit, NES and Game Boy channel) are spread over the knob's turn, so the whole turn reaches every channel.
- A keyboard plugged into the synth's USB port (host mode) keeps a map of its own, found again by its USB product name, for up to 4 keyboards; when a fifth learns, the one learned longest ago is forgotten. Everything else (the TRS jack, Bluetooth, a computer) shares one map, which a keyboard on the USB port also uses until it learns something.
- CC120 to CC127 (all notes off and the like) always do what they say and can't be learned.
- Knobs set to relative (endless knobs that send "up" and "down" in place of a value) don't work: set them to absolute.
- The M-VAVE SMK-37 Pro and Elite send their keys on channel 1 and their pads on channel 10, out of the box, so the pads play the [kit](#drums-and-sound-effects) as they come.
- The MPK mini IV sends its DAW and transport buttons on USB MIDI ports of their own; the synth listens to its first port only, which carries the keys, pads, wheels, pedal and knobs. For its knobs and pads to reach the synth, use one of its user presets, not the DAW or Plugin preset. As tested:

| MPK mini IV | Sends | On the synth |
|---|---|---|
| Keys | Notes on channel 1 | Play |
| Pads, banks A and B | Notes 36 to 51 on channel 10 | Play the kit |
| Pitch and mod dials | Pitch bend and CC1 (vibrato depth) | Bend and vibrato |
| Knobs 1 to 8 | CC24 to CC31 | Nothing until learned |
| Main dial, its click, pad bank, bank − and + | CC14, CC13, CC12, CC80, CC81 | Nothing; knob learn leaves them alone, so pressing one while learning does no harm |
| Transport, undo, repeat, overdub, shift, tap tempo | Its DAW port | Not heard |
| ARP, LATCH, note repeat | Nothing (they work inside the keyboard) | — |

### Panel board

For playing without a keyboard's knobs, or to see what is set: a screen and four push encoders, bare EC11s or KY-040 modules, set out as the screen's four places. The screen shows a page of four settings, each above the encoder that turns it.

The encoders mount on the case's keyboard deck by their own nuts and the screen on a plate behind the case's screen opening ([hardware/case](hardware/case/README.md)), with Dupont leads to their headers on the main board: [hardware/main_board](hardware/main_board/README.md#the-panel) has the headers' pins.

| Page | Top left | Top right | Bottom left | Bottom right |
|---|---|---|---|---|
| Play | Channel being edited | Program: instrument or preset | Volume | Kit volume |
| Tone | Duty, or the wave's shape | Decay | Sweep (Game Boy pulses) | Pan (Game Boy) |
| Vibrato | Depth | Rate | | |
| Arp | Arpeggiator | Rate | Range | Chord |
| Scale | Scale | Root | Tempo | |
| Chips | NES engine's channels | Game Boy engine's channels | Kit channel | Which chips play the kit |

| To | Do this |
|---|---|
| Change a setting | Turn the encoder below it. Volume, vibrato and tempo move faster when turned quickly. |
| Go to the next page | Push any encoder |
| Go back to Play | Hold any encoder for half a second |
| Save a preset | On Play, choose the preset with Program, set the sound, then hold the Program encoder: the top line says "Saved to preset n" and the LED flashes green, as with CC112 |

- The top line shows the page and what plays on the channel being edited, such as "Ch 5 GB pulses".
- The screen shows the settings as they are, whatever changed them: the encoders, a keyboard's knobs, a preset, or a computer.
- A setting that does nothing on that channel shows "-": duty on the triangle, sweep on the NES.
- Scale, root, tempo and the chips' channels are the same on every channel.
- The encoders are read by the S3's pulse counters, so a quick turn doesn't lose clicks. If one turns the wrong way, swap its A and B pins in the settings.
- The screen module takes 3.3 V.

| Screen | How it shows the pages | Pins |
|---|---|---|
| 0.96" SSD1306 OLED, 128 × 64, I2C | As drawn | GND, VDD, SCK, SDA |
| ST7789 color LCD, SPI, such as the 1.47" 172 × 320 | Turned sideways, twice the size in the middle, in two colors (amber on black unless changed) | VCC, GND, DIN, CLK, CS, DC, RST, BL |

ST7789 notes:

- The ST7789 can't be heard back (it has no data line out), so the synth can't tell whether one is fitted.
- A picture cut off along one long edge, with garbage along the other, means the offset is wrong for that screen. 172 × 320 screens use 34, 170 × 320 use 35, 240 × 320 use 0.
- Black showing as white: turn off "invert colors". Blue showing as red: turn on "red and blue swapped".
- Upside down: turn on "turn the picture upside down".
- CS and RST wired to GPIOs instead of tied on the board: set their GPIOs in the settings. SPI mode 0 works then too.
- Garbled now and then over long leads: lower the SPI clock.

### BLE pairing

The first device to connect pairs. After that, only paired devices get in, unless BOOT is pressed: that opens pairing to a new device for 60 s. The LED shows the state:

| LED | Meaning |
|---|---|
| Slow blue blink | Nothing paired yet: any device can connect |
| Fast blue blink | Pairing is open |
| Steady blue | A device is connected |
| Off | Waiting for a paired device |
| Steady yellow | Knob learn is held |
| Green flash | Something was saved: a preset or a learned knob |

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

[`tools/controls_check/check.sh`](tools/controls_check/check.sh) checks the keyboard controls: knob learn in either order, the setting each key picks, the knob ranges, a map for each keyboard found again by name, the MPK mini IV's ports and buttons, and the maps saved and loaded again.

[`tools/menu_check/check.sh`](tools/menu_check/check.sh) checks the panel board's menu: what each encoder sends on each kind of channel, the pages, saving a preset, and that every value fits in its place on the screen. Give it a folder (`check.sh pages/`) and it draws each page there as a picture, plus one as a 172 × 320 ST7789 shows it. The screen's font comes from the X11 "misc-fixed" fonts, which are public domain; [`tools/font/make_font.py`](tools/font/make_font.py) makes it.

[`tools/perform_check/check.sh`](tools/perform_check/check.sh) checks the playing layer. First it checks the layer's MIDI against a stand-in for the chips that records what it is sent and when: note order and timing, MIDI clock, the pedal, the scale, chords, instruments, the kit and presets. Then it runs the real chips behind the layer. It checks that with nothing set the sound is the same, sample for sample, as the chips alone, and that the engines go back to their power-on settings after an instrument. It also checks that the kit sounds on both chips, and that a voice it used sounds afterwards as it did before. It also has three other uses:

- `check.sh play song.mid song.wav` plays any MIDI file through the whole chain into a WAV, arpeggiator and all, as the synth would play it.
- `check.sh demo tune.wav tune.mid` writes a tune that uses the arpeggiator, chords, the scale and instruments, and its MIDI.
- `check.sh kit-demo tune.wav tune.mid` does the same for a tune with the kit's drums and sound effects.

The tunes are in [`examples/`](examples/), as MIDI files to play into the synth from a DAW or a phone, and as FLAC recordings of how they should sound. Each MIDI file starts by setting the NES engine to channel 1 and the Game Boy engine to channel 5 (and the kit demo the kit to channel 10), so the synth needs nothing set beforehand.

| Tune | What plays |
|---|---|
| [`chip-demo`](examples/chip-demo.mid) ([listen](examples/chip-demo.flac)) | Game Boy lead on channel 5, wave bass on 7, noise hats on 8; the NES triangle (3) and pulses (1) join halfway |
| [`arp-demo`](examples/arp-demo.mid) ([listen](examples/arp-demo.flac)) | A minor at 120 bpm. The Game Boy pulses arpeggiate held triads up and down over two octaves (Pluck); the NES pulses play scale-triad chip chords on the offbeats (Pluck); triangle bass; Game Boy noise drums; the second time round, a tune on the wave (Vibrato). It ends on a chip chord with Tremolo, fading as it is let go. |
| [`kit-demo`](examples/kit-demo.mid) ([listen](examples/kit-demo.flac)) | C major at 120 bpm, with the kit on channel 10. Four bars of Game Boy drums under a Game Boy arpeggio, a triangle bass and an NES lead (Blip), with a coin and a jump on the Game Boy pulses. Then four bars of NES drums, cutting into the bass as NES drums do, with a tune on the Game Boy wave, and a power up and a laser on the NES pulses. It ends on a crash and a fanfare. |

## Still to decide

- The CC numbers for playing (CC104–113) are kept as they are for now. They sit in MIDI's undefined range, and knob learn means no keyboard has to send them.
- Ready-made knob maps for particular keyboards. The MPK mini IV's knobs send CC24 to CC31 (read off the keyboard, see above); the factory knob CCs of the M-VAVE SMK-25 and SMK-37 aren't in their manuals (the SMK-37 Pro's and Elite's knobs, faders and pads are set up in M-VAVE's MIDI Suite); read off a keyboard with a MIDI monitor or MIDI Suite, each could come with its knobs already set up.
- Arpeggio steps on the NES pulses start the pulse's wave over, as a new note does on the real chip, which may buzz faintly at the fastest rates. A small hook in the NES engine could change the pitch without that, and The_SynthNES would still sound the same: to decide after listening on the hardware.
- Whether the synth should come back at power-on as it was left (instruments, arpeggiator, scale, tempo), not only with presets.
- The board: 50 × 70 mm for milling, like The_SynthNES's board, with the dev board's antenna kept clear.
