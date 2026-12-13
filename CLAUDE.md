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
- `main/gb_synth.cpp`: Game Boy (DMG) engine of our own, from Pan Docs; same MIDI map/CC layout and control/audio
  split as nes_synth. 4.194304 MHz timers stepped event to event per sample (exact box filter; about a quarter of the
  NES engine's cost), always-on DACs + DMG HPF (0.999958/cycle), stereo NR51-style pan (CC10). Extras: CC70 = wave
  shape on ch 3 (8 built-in), CC75 decay 8 zones (top = hold), CC78 sweep (64 off) on both pulses (hardware: CH1
  only), wave velocity -> 100/50/25 %. Noise table: 16 realizable (r, s) rates, 64 Hz-524 kHz. OUTPUT_GAIN matched to
  the NES pulse at A4.
- `main/chips.cpp`: between the MIDI task and both engines. CC102/CC103 on any channel set the NES/GB first channel
  (1-13, 0 = off; consumed, not forwarded); channel messages are moved down to 0-3 per engine; SysEx/system go to both.
  Both engines always render (an engine switched off fades, no click); NES samples pass through untouched and GB is
  added in int64 and clipped, so `nes_synth.cpp` and engine_check stay valid. main.c saves the channels in NVS
  ("chips": nes_ch, gb_ch) 2 s after they stop changing; menuconfig gives the defaults (1 and 5).
- `tools/gb_check/check.sh [tune.wav [tune.mid]]`: PC checks for gb_synth + chips (pitch, shapes, pan, sweep, noise,
  decay, channel CCs, NES bit-exact through chips), optional demo WAV + its MIDI. Run after touching either.
- `main/perform.cpp`: the playing layer above chips: arpeggiator (CC104 mode, CC105 rate, CC106 octaves; MIDI clock or
  internal tempo CC110), chord per key (CC107; with the arp off = "chip chord", a frame a note, tied), scale (CC108 +
  root CC109, global, skips noise channels), sustain pedal (CC64, also latches the arp), instruments by Program Change
  (FamiTracker-style macros: volume, duty as CC70 values, arp, relative pitch; loop + release points). Plays the
  engines with MIDI only (CC7 x sqrt(macro/15), CC70, pitch bend, note off+on for arp steps), so nes_synth.cpp stays
  untouched; made messages go as SYNTH_SRC_SELF. Runs in the audio task: the control calls push onto a lock-free SPSC
  queue (perform_midi/_knob/_midi_reset/_all_notes_off return false when full; main.c retries), perform_render drains
  it before each sample, so arp steps and macro frames are sample-exact and only the audio task touches the engines.
  Timers are skipped until the next due sample (`findDue`). Leaving an instrument restores the player's CC7/70/75/bend,
  or `chips_default_cc` (each engine's power-on value: NES and GB decay differ; also handles CC1/10/76/78).
- Kit (perform.cpp, "the kit"): channel 10 by default (CC111, kept in NVS "kit_ch"; menuconfig default). Keys 35-59 GM
  drums (lower keys +24), 60-71 effects (+1/+2 octaves above). Kit PC 0-3 = which engine plays drums/effects. A sound
  is 1-2 Parts, each frame steps {note, level, frames, slide, fade} on one voice: level as CC7 (kit CC7 x velocity x
  sqrt(level/15)), notes only on change (so noise runs on and the triangle keeps its phase). While a part plays, its
  MIDI channel is `borrowed`: every perform output to it goes through `toChips` and is dropped; `giveBack` resends the
  CCs the kit touched (7/75/70/1/78, bend; 10/76 if the player set them) via `sendUserCC(force)` and re-sounds held
  notes. `soft` parts (kick/tom noise click, snare triangle) only play on a free voice. CC102/103 and all notes off end
  the kit first. Drums on NES borrow the triangle, so an NES bass cuts on kicks (authentic); the NES mixer makes the
  noise louder or softer depending on where the halted triangle stopped (chip behavior, so the chain check uses
  noise-only hits for the NES noise).
- Presets: programs 16-31 per channel; 16 bytes each (version 1, instrument, arp mode/rate/octaves, chord, CC1/7/10/70/
  75/76/78, 0xFF = never set). An empty one keeps the settings; CC112 rising to >=64 saves into the channel's last
  chosen preset (instrument PCs keep the slot). Saves go audio -> control through an SPSC outbox
  (`perform_preset_saved`); main.c writes the whole table as one NVS blob ("presets") at once and flashes the LED
  green (`panel_flash_saved`); `perform_preset_load` at boot checks each one.
- `main/controls.c` (keyboard controls, MIDI task, plain C): every player message passes through it before
  perform_midi. Per-CC map of functions (0 = pass); CC113 = learn (hold, turn a knob, press a key: note % 24 picks the
  setting, table in controls.h/README; either order; keys while learning are swallowed with their note-offs).
  Functions send the synth's own CCs (channel ones scaled to 0-13/0-16), Program Change (25 steps: 0-8, 16-31, sent
  once per value), kit volume (CC7 on the kit channel). Maps: [0] shared (TRS, BLE, USB device, unlearned host
  keyboards) + 4 per USB product name (copy of shared on first learn, oldest stamp replaced); one NVS blob "kmaps"
  saved at once on change (green flash); LED yellow while learn held. Profiles by product-name prefix: MPK mini IV
  takes cable 0 only (its ports 2-4 carry DAW/transport). usb_midi_host passes the device slot and gives
  `usb_midi_host_product(slot)`; main.c polls names every 5 ms. CC120-127 always pass. Relative knobs unsupported.
  `tools/controls_check/check.sh` (gcc, stub perform_kit_channel).
- `tools/perform_check/check.sh`: logic checks against `spy_chips.cpp` (records what reaches the chips with sample
  times), then chain checks with the real chips (nothing set = bit-identical to chips alone; restore after
  instruments; kit sounds and the voices sound the same afterwards). `check.sh demo|kit-demo out.wav [out.mid]`,
  `check.sh play in.mid out.wav` (any MIDI file through the whole chain). Engines can only init once per process (the audio side keeps trigger counts), so the chain tool forks a child
  per render. `tools/common/smf.h`: WAV and MIDI file read/write for the tools.
- `examples/`: chip-demo, arp-demo and kit-demo as .mid (sets CC102/103 first, kit-demo CC111) and .flac. Regenerate
  after sound changes.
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
  core 0: one queue fed by the TRS, BLE and USB callbacks, handed on to perform's queue, which the audio task drains
  before each sample (so the engines' settings have one writer, the audio task); it also polls the knobs, the USB
  switch and the BLE/USB connections every 5 ms (a drop = all notes off). NimBLE pinned to core 0. FreeRTOS at 1000 Hz.
- Settings in `idf.py menuconfig` under "Progestertone" (`CONFIG_PROGESTERTONE_*`). Pins (defaults, all on the dev board's
  left row): knobs GPIO4/5/6 (ADC1), I2S BCK 15 / DIN 16 / LCK 17, MIDI in 18, USB switch 8, BOOT = pairing, LED 48.
- BLE names (user's choice): short name "PRGSTRT1" in the advertisement (flags 3 + 128-bit UUID 18 + name 10 = all
  31 bytes, so 8 chars max, marked as shortened), full name "Progestertone" in the scan response (29 chars max) and as
  the GAP device name. `ble_midi_init(name, short_name, ...)`; same string twice = complete name, no scan response.
- Builds with no warnings (switch and fixed-host configs both checked); not run on hardware.

## Decisions
- A live-play instrument, not a groovebox: no sequencer (sequence from a DAW or phone app). On top of the engines, in
  this order: instrument macros + arpeggiator (MIDI clock sync) + chord-per-key/scale, then drum kit, SFX, presets
  (both done: perform.cpp); controls from the connected keyboard (done: controls.c; knob learn, a map per USB product
  name; the default map is the synth's own CCs, since no keyboard's factory knob CCs could be confirmed); optional
  daughter-board panels (SSD1306 + KY-040 encoders + buttons, or pots; GC9A01 later).
- Arp, chord and instrument settings are per MIDI channel; scale, root and tempo are global. Only user presets
  (programs 16-31, saved with CC112) and the engine/kit channels are kept in flash; everything else is power-on at
  power-on. Programs 9-15 and past 31 mean no instrument. Kit sounds are one-shot (note-offs ignored).
- Two engines on four channels each, moved by one CC per engine (not per voice). Same channels = layered.
- ESP32-S3 over the original ESP32: native USB (USB MIDI, USB sound input, USB host) beats Classic Bluetooth headphones.
- USB: both device (USB MIDI + USB Audio Class sound input, as The_SynthNES) and host (keyboard such as the MPK Mini IV
  straight in, HRT's `usb_midi_host.c`), chosen with a switch: one native port, so never both at once. Switch read at
  boot; flipping it restarts (simpler and safer than tearing one USB stack down for the other).
- USB power is unsolved on the bare dev board: host needs the USB-OTG pads bridged (5 V out), device needs them open.
  The carrier board should switch VBUS with a second pole of the mode switch.

## Next
1. Panel daughter boards: SSD1306 + KY-040 encoders + buttons, or pots; GC9A01 later. A panel menu could add preset
   "save as" (now only: choose an empty preset or the current one, then CC112), and show knob learn.
2. Hardware bring-up: USB device (MIDI + sound input in a DAW) and host (MPK Mini IV), BLE, TRS. Listen for audio
   glitches when NVS writes (preset save, channel save, knob learn): flash writes stall the cache, and core 1 may run
   flash code. Check the MPK mini IV's product string and that cable 0 is its "MIDI Port".
3. A 50 x 70 mm board for milling (rules as The_SynthNES's board), dev board antenna kept clear; then a case.

## Later (open choices the user asked to keep, 2026-12-12)
- CC104-113 are placeholder numbers; kept through the keyboard-controls step (undefined range, and knob learn means no
  keyboard must send them).
- Built-in knob maps per keyboard need the factory knob CCs (neither the MPK mini IV manual nor the SMK-37 Pro/Elite
  manuals give them: the SMK knobs/faders/pads are set in M-VAVE MIDI Suite; SMK-37 Pro/Elite: 8 endless encoders x2
  banks, 4 faders x2, 16 pads x2, Globe menu defaults keys ch 1, pads ch 10; USB audio device named "SMK-37 Pro" /
  "SMK-37 Elite", BLE MIDI "SMK-37 Elite_BLE"; USB product string itself not stated). The user could read them off with a MIDI monitor; profiles in controls.c take a cable mask today, a map
  could be added.
- Programs past 8 (and 9-15) mean no instrument; 16-31 are user presets. Fine for now, revisit if built-in presets come.
- Power-on state: only presets and channels are kept; restoring the last playing state at power-on is undecided.
- NES pulse arpeggio steps are note-off + note-on, which resets the pulse sequencer ($4003 behavior) and may buzz
  faintly at frame rates. A small nes_synth.cpp hook (pitch change without the reset) would smooth it and keep
  engine_check identical; the user decides after listening on hardware.
