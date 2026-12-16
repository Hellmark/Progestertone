# Main board

A 100 × 70 mm board that the dev board plugs into, with everything that connects to the outside: the TRS MIDI in jack and its H11L1 circuit, the GY-PCM5102 DAC board, a USB-A socket for a keyboard, headers for the mode switch, and the panel's headers. The screen, the encoders and the buttons plug straight in on Dupont leads. It is laid out for **milling on double-sided copper-clad**: everything is through-hole and soldered on the bottom, and the holes aren't plated.

This is v2. v1 (100 × 70 mm, with rows of pins for a separate panel hub board) is in the git history, up to commit 3cc9d72.

| Top (GND plane) | Bottom (traces) |
|---|---|
| ![Top copper](pcb_top.png) | ![Bottom copper](pcb_bottom.png) |

Both pictures look down through the board from the top, with the labels (yellow) on both.

## Layout

| Where | What |
|---|---|
| Right | The dev board in two 1 × 22 sockets, its USB-C ports at the bottom edge and its antenna at the top, over bare board |
| Top left | The progesterone molecule and the name, milled out of the top plane |
| Left of the sockets | The H11L1 and its bridge, the SWITCH header, and the left side's panel headers: ENC 1, ENC 2 and BTN 2 lying across, 3V3 OUT at the top |
| Right of the sockets | The right side's panel headers in two columns: ENC 3, BTN 1, SCREEN, ENC 4, and 3V3 IN |
| Bottom edge, left | The DAC board, lying along the edge with its jack (the audio out) facing out, and the MIDI IN jack under it, also facing out. The DAC stands about 11 mm up on its socket, and the jack is about 5 mm tall. |
| Bottom edge, right | The USB-A socket for a keyboard, beside the dev board's USB-C ports |

So all the connectors are on one edge: MIDI in, audio out, the dev board's two USB-C ports and the USB-A socket.

## Connectors

| Connector | Takes |
|---|---|
| MIDI IN | A TRS MIDI cable, Type A or Type B: the diode bridge passes either way round. The sleeve is left open, as the MIDI spec asks. |
| DAC | The GY-PCM5102 board, in a 1 × 6 female socket: BCK, DIN and LCK on GPIO15, 16 and 17, its SCK to GND and its VIN to 5 V. Its jumpers as on The_SynthNES: FLT=L, DEMP=L, XSMT=H, FMT=L. |
| USB-A | A class-compliant MIDI keyboard, when the synth is a USB host. On GPIO19 and 20, the same lines as the dev board's right USB-C port. |
| SWITCH, 5V OUT | The mode switch: see below |
| ENC 1 to 4, SCREEN, BTN 1 and 2 | The panel: see below |
| 3V3 OUT, 3V3 IN | One Dupont lead between them: see below |

### The mode switch

A two-pole toggle (an MTS-202, DPDT ON-ON) on the case, wired with Dupont leads:

| Switch | Wire to | Does |
|---|---|---|
| Pole 1, middle lug | SWITCH pin 1 (GPIO8) | Host mode when joined to GND |
| Pole 1, one end lug | SWITCH pin 2 (GND) | |
| Pole 2, middle lug | SWITCH pin 3 (5 V) | |
| Pole 2, end lug on the same side as pole 1's | 5V OUT | 5 V to the USB-A socket, only in host mode |

5 V and the USB-A's 5 V are on two headers because 5 V is on the dev board's left row and USB on its right: no trace can cross a socket row, so the switch's second pole makes that crossing. With the switch off (device mode, for a computer) the USB-A socket has no power, and the dev board's USB-OTG pads stay open.

The board takes its power from the dev board's left USB-C port (COM), or from a computer on the right one in device mode. A keyboard on the USB-A socket draws its current from that.

### The panel

The four KY-040 encoders mount on the [case](../case/README.md)'s keyboard deck by their own nuts and the screen on a plate behind its screen opening, each with a Dupont lead to its header here. Pin 1 of each header is its square pad.

| Header | Pins, from pin 1 | Takes |
|---|---|---|
| ENC 1 to ENC 4 | CLK, DT, SW, +, GND | A KY-040 each, in the module's own pin order, so a 5-wire lead goes straight across. ENC 1 is the top left encoder, ENC 2 top right, ENC 3 bottom left, ENC 4 bottom right. |
| SCREEN | GND, 3.3 V, SCK, SDA, RST, BL, CS, DC | The OLED on pins 1 to 4 (its GND, VDD, SCK, SDA), or an ST7789 on all 8 (its pins are in another order, so its lead crosses over: GND, VCC, CLK, DIN, RST, BL, CS, DC). RST and BL are tied to 3.3 V here, and CS to GND. |
| BTN 1, BTN 2 | Signal, GND | A button each, for later (the firmware doesn't read them yet) |
| 3V3 OUT, 3V3 IN | One pin each | One single Dupont lead from 3V3 OUT to 3V3 IN, over the dev board |

| Header | GPIOs (the firmware's defaults) |
|---|---|
| ENC 1 | 9, 10, 11 (CLK, DT, SW) |
| ENC 2 | 12, 13, 14 |
| ENC 3 | 42, 41, 40 |
| ENC 4 | 39, 38, 47 |
| SCREEN | 2 (SCK on the OLED, CLK on the ST7789), 1 (SDA, DIN), 21 (DC, ST7789 only) |
| BTN 1, BTN 2 | 45, 46 |

- **3.3 V reaches the panel two ways.** It is on the dev board's left row only, and no trace can cross a socket row. On the left, W1, a track on the top copper, takes it over the DAC lines to ENC 1 and ENC 2. On the right, it comes in on the 3V3 IN pin, so ENC 3, ENC 4 and the screen have no 3.3 V until that lead is fitted.
- The KY-040s must run on 3.3 V, not 5 V: their pull-ups on CLK and DT go to their + pin, and the ESP32-S3's pins take 3.3 V at most.
- **ST7789:** CS tied low and RST tied to 3.3 V are what the firmware expects by default: CS and RST −1, SPI mode 3. The screen is reset by command, and it needs only CLK, DIN and DC from the dev board.
- GPIO45 and 46 are pins the chip reads at power-up. A button to GND on each is safe there: open, as they are at power-up, is what the chip wants.

## Before milling

| Check | Assumed in the design | If it's different |
|---|---|---|
| The USB-A socket's pin 1 (5 V) | At the footprint's pin 1, as on the Molex 67643, whose hole layout the 91-US01-112 sockets share (pins 2.5, 2.0 and 2.5 mm apart; tabs 13.14 mm apart, 2.71 mm in front of the pins). The socket's front is 10.30 mm ahead of its pins and the board edge 9.27 mm, so it stands about 1 mm out. | Check with a meter against a plug before soldering the first one: if 5 V is at the other end of the row, `kicad/progestertone.pretty/USB_A_90deg.kicad_mod` needs its pins mirrored |
| The dev board's row spacing | 25.4 mm, as on HRT's carrier | Move the right row in `kicad/progestertone.pretty/ESP32-S3_DevKit_Socket.kicad_mod` |
| The TRS jack's pins | The PJ-307-style jack as measured for The_SynthNES | `kicad/progestertone.pretty/Jack_3.5mm_PJ-307_5pin.kicad_mod` |

## Milling

| Item | Value |
|---|---|
| Copper | Double-sided. Bottom: traces and pads. Top: one GND plane, cleared 0.6 mm around every hole, the wire vias' pads, and W1's 3.3 V track. Along each socket row and header the cleared rings run together into one bare strip. |
| Traces, gaps | 0.6 mm traces, 0.4 mm isolation; copper stays 0.6 mm in from the board edge. Nothing is narrower than 0.6 mm: where holes sit close together, the top plane's cleared rings run together into one bare strip. The molecule's lettering is the exception: the copper inside the name and beside the top right O is narrower (down to 0.44 mm), and DRC warns about it three times. |
| Pads | At least 2 mm, except the USB-A's four pins: 1.6 × 2.6 mm ovals, as they are only 2.0 mm apart |
| Drills | 0.8 mm (resistors, diodes, capacitor, opto socket, W1, vias), 1.0 mm (sockets, headers, USB-A pins), 1.7 mm (MIDI jack), 2.3 mm (USB-A tabs), 3.2 mm (mounting holes) |
| Files | `gerber/main_board-B_Cu.gbl`, `gerber/main_board-F_Cu.gtl`, `gerber/main_board-Edge_Cuts.gm1`, `gerber/main_board.drl` |

- The bottom layer is drawn as seen from the top, as Gerbers always are; mirror it for milling the bottom (FlatCAM's double-sided tool does this).
- **Antenna area:** the top 13 mm of the board from 45.5 mm in from the left edge across to the right edge must be bare on **both** sides, or the Bluetooth range suffers. The Gerbers have no copper there, but isolation milling alone leaves it: clear it with the mill, or score round it and peel the copper off.
- Copper areas between traces on the bottom are GND, joined to the GND pins; isolation milling leaves them anyway.

## Assembly

1. **Fourteen wire vias.** Push a bit of wire through each and solder both ends. Twelve join GND on the two sides; in mm from the top-left corner:
   - (79.5, 14.5), beside the right socket row's first pin (GND).
   - (88.25, 19.5), left of SCREEN's pin 7.
   - (91.0, 37.5), below SCREEN's pin 1.
   - (86.75, 47.0), right of BTN 1's GND pin.
   - (88.25, 52.75), left of ENC 4's GND pin.
   - (93.75, 56.5), above the USB-A socket.
   - (43.0, 39.0), above SWITCH's pin 2.
   - (30.0, 40.25), right of the capacitor.
   - (36.0, 52.75), below ENC 1's GND pin.
   - (2.25, 51.75), above the DAC socket's pin 1.
   - (13.75, 51.75), above the MIDI jack.
   - (47.25, 67.0), beside the left socket row's last pin (GND).

   The other two are W1's holes, (37.5, 21.0) and (37.5, 46.4), at the ends of the 3.3 V track on the top: they take 3.3 V from the bottom up to the track and back down to ENC 1 and ENC 2.
2. The low parts: the BAT85 diodes (band = cathode, the square pad) and R1, standing upright, and the capacitor.
3. **R2 (1k) lies flat**, its legs bent 15.24 mm apart: the three DAC lines run under it on the bottom.
4. The DIP-6 socket for the H11L1 (notch toward the top).
5. **The MIDI IN jack before the DAC socket**: it sits under the DAC board.
6. The 1 × 6 female socket for the DAC, the two 1 × 22 female sockets for the dev board, and the male headers. Plug the dev board and the DAC board into their sockets while soldering, so they line up.
7. The USB-A socket. Its GND pin and shell tabs join the GND copper solidly, not by thin spokes, so they take a little longer to heat.

The dev board stands about 11 mm up on its sockets, so the M3 screw under its middle goes in before the dev board does. The other three M3 holes are at the top corners and left of the ENC 1 header.

The H11L1 runs on 5 V here (HRT's runs on 3.3 V): it takes 3 to 15 V, and its output is open-collector, still pulled up to 3.3 V by R2. That way the MIDI circuit needs 3.3 V only through R2, which is what lets the DAC lines pass under it.

## Parts

| Ref | Part | Notes |
|---|---|---|
| U1 | ESP32-S3-WROOM-1 N16R8 dev board, two USB-C | In two 1 × 22 female 2.54 mm sockets |
| U2 | H11L1 | In a DIP-6 socket |
| D1–D4 | BAT85 Schottky diode | The MIDI in bridge. 1N4148 works too, with less margin for 3.3 V senders. |
| R1 | 220 Ω | Upright |
| R2 | 1 kΩ | Flat, 15.24 mm between the holes |
| C1 | 100 nF ceramic, 2.5 mm pitch | |
| J1 | 3.5 mm TRS jack, PJ-307-style, 5 pins | MIDI IN |
| J2 | GY-PCM5102 DAC board | In a 1 × 6 female socket |
| J3 | USB-A socket, female, right-angle, through-hole | 4 pins and two shell tabs |
| J4 | 1 × 3 male pin header | SWITCH |
| J5 | 1 × 1 male pin header | 5V OUT |
| J6–J9 | 1 × 5 male pin header | ENC 1 to ENC 4 |
| J10 | 1 × 8 male pin header | SCREEN |
| J11, J12 | 1 × 2 male pin header | BTN 1, BTN 2 |
| J13, J14 | 1 × 1 male pin header | 3V3 OUT, 3V3 IN |
| — | MTS-202 toggle switch (DPDT ON-ON) | On the case |

Leads, all female-to-female Dupont, about 20 cm:

| Lead | For |
|---|---|
| 4 × 5-wire | The encoders |
| 1 × 4-wire (8-wire for an ST7789) | The screen |
| 1 single | 3V3 OUT to 3V3 IN |
| 4 single | The mode switch |

`main_board_BOM.csv` has the parts list from the schematic.

## Files

| Path | What it is |
|---|---|
| `kicad/` | The KiCad project: open `main_board.kicad_pro`. `main_board.kicad_dru` allows the USB-A pins' narrow copper ring. |
| `generator/` | The Python that writes the board and schematic from `generator/design.py`, adapted from the v1 panel hub's |
| `build.sh` | Ran the generator, checked the schematic (ERC) and board (DRC), and wrote the milling files, schematic PDF, parts list and pictures. No longer to be run: see below. |
| `gerber/` | Milling files |
| `logo/progesterone.svg` | The molecule's drawing |
| `main_board_schematic.pdf`, `main_board_BOM.csv` | Schematic and parts list |

The board has been edited by hand in KiCad since it was generated: the progesterone molecule and the name, brought over from the v1 panel hub, are milled out of the top plane in the top left, and a logo under the dev board. `build.sh` writes the board again from scratch and would undo that, so the KiCad board is the design now. After changing it, export the milling files from KiCad (File → Fabrication Outputs → Gerbers, then Drill Files, with the F.Cu, B.Cu and Edge.Cuts layers, into `gerber/`).

The molecule and the logo are rule areas on F.Cu that keep the plane's copper out, so their shapes are milled away like the knockout text. The molecule's drawing is `logo/progesterone.svg`, at five times the board size: regular rings, every line 2.2 mm (0.44 mm on the board, a little over the 0.4 mm isolation gap), 3.0 mm of copper (0.6 mm) between any two milled lines, one wedge taper and one dash pattern. The board places it at 1:5, turned round 180°, with ring A's center at (134.0, 108.082) on the KiCad sheet.

| Rule | Drawing | Board |
|---|---|---|
| Narrowest milled line | 2.0 mm | 0.4 mm, the isolation gap |
| Narrowest copper the plane keeps | 2.5 mm | 0.5 mm; KiCad drops anything thinner and the lines either side merge |

## Ordering one made

These boards are milled at home, but anyone without a mill can have one made and assembled by JLCPCB or PCBWay from the files in `fab/`.

| Path | What it is |
|---|---|
| `fab/kicad/` | A copy of the board for the board houses. The MIDI jack is a BOOMELE PJ-307C, which they stock, with the tracks under it moved; the USB-A is the Molex 67643; the H11L1 is soldered in without a socket; W1's holes need no wire, as the plated holes join its track to the bottom. Changes to the milled board have to be copied over by hand. |
| `fab/parts.csv` | Every part, with its LCSC and maker part numbers |
| `fab/make_fab.sh` | Exports the Gerbers, drill files, and each house's BOM and placement file from `fab/kicad/` |
| `fab/main_board_gerbers.zip` | The file to upload |
| `fab/jlcpcb_BOM.csv`, `fab/jlcpcb_CPL.csv` | For JLCPCB |
| `fab/pcbway_BOM.csv`, `fab/pcbway_centroid.csv` | For PCBWay |

The ESP32-S3 dev board and the GY-PCM5102 board plug in afterwards. The screen, the encoders, the switch and the leads aren't on the board, so they aren't on the list.
