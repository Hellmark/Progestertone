# Changelog

## 2026-12-12

Progestertone is the ESP32-S3 version of The_SynthNES, now a project of its own. Its first firmware, written on ESP-IDF, plays the NES sound engine through the PCM5102A from the TRS MIDI jack and from BLE MIDI, and reads the three knobs when they are fitted. The engine is The_SynthNES's, copied unchanged, and a check renders the same MIDI through both copies on a PC and finds the samples identical. The BLE MIDI and the MIDI input come from HRT, so pairing works the same way: the first device pairs, and BOOT lets another one in. The pins sit together on the dev board's left row, ready for a board. Over Bluetooth it shows up as Progestertone; scanners that only read the advertisement itself see the short name PRGSTRT1, as the full name doesn't fit beside the MIDI service ID. It builds but hasn't run on hardware yet. USB is next: it will be a USB MIDI and sound device for a computer or a host for a keyboard, chosen with a switch.
