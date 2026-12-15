# Main board

A 100 × 70 mm board that the dev board plugs into, with everything that connects to the outside: the TRS MIDI in jack and its H11L1 circuit, the GY-PCM5102 DAC board, a USB-A socket for a keyboard, and headers for the mode switch. Rows of pins beside the dev board's sockets take the panel hub's leads. It is laid out for **milling on double-sided copper-clad**: everything is through-hole and soldered on the bottom, and the holes aren't plated.

| Top (GND plane) | Bottom (traces) |
|---|---|
| ![Top copper](pcb_top.png) | ![Bottom copper](pcb_bottom.png) |

Both pictures look down through the board from the top, with the labels (yellow) on both.

## Layout

| Where | What |
|---|---|
| Right | The dev board in two 1 × 22 sockets, its USB-C ports at the bottom edge and its antenna at the top, over bare board |
| Beside the sockets | A row of male pins 5.08 mm out from each socket row, each joined to the dev board pin beside it: the panel hub's leads plug in here, pin by pin, as its README says for the dev board. The left row has all 22 pins; the right row stops at IO21, as the panel needs nothing below it. |
| Bottom edge, left | The DAC board, lying along the edge with its jack (the audio out) facing out, and the MIDI IN jack under it, also facing out. The DAC stands about 11 mm up on its socket, and the jack is about 5 mm tall. |
| Bottom edge, right | The USB-A socket for a keyboard, beside the dev board's USB-C ports |
| Left of the sockets | The H11L1 and its bridge, and the SWITCH header |

So all the connectors are on one edge: MIDI in, audio out, the dev board's two USB-C ports and the USB-A socket.

## Connectors

| Connector | Takes |
|---|---|
| MIDI IN | A TRS MIDI cable, Type A or Type B: the diode bridge passes either way round. The sleeve is left open, as the MIDI spec asks. |
| DAC | The GY-PCM5102 board, in a 1 × 6 female socket: BCK, DIN and LCK on GPIO15, 16 and 17, its SCK to GND and its VIN to 5 V. Its jumpers as on The_SynthNES: FLT=L, DEMP=L, XSMT=H, FMT=L. |
| USB-A | A class-compliant MIDI keyboard, when the synth is a USB host. On GPIO19 and 20, the same lines as the dev board's right USB-C port. |
| SWITCH, 5V OUT | The mode switch: see below |
| PINS (two rows) | The panel hub's leads; the GPIO number of each pin is in the pictures |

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

## Before milling

| Check | Assumed in the design | If it's different |
|---|---|---|
| The USB-A socket's pin 1 (5 V) | At the footprint's pin 1, as on the Molex 67643, whose hole layout the 91-US01-112 sockets share (pins 2.5, 2.0 and 2.5 mm apart; tabs 13.14 mm apart, 2.71 mm in front of the pins). The socket's front is 10.30 mm ahead of its pins and the board edge 9.27 mm, so it stands about 1 mm out. | Check with a meter against a plug before soldering the first one: if 5 V is at the other end of the row, `kicad/progestertone.pretty/USB_A_90deg.kicad_mod` needs its pins mirrored |
| The dev board's row spacing | 25.4 mm, as on HRT's carrier | Move the right row in `kicad/progestertone.pretty/ESP32-S3_DevKit_Socket.kicad_mod` |
| The TRS jack's pins | The PJ-307-style jack as measured for The_SynthNES | `kicad/progestertone.pretty/Jack_3.5mm_PJ-307_5pin.kicad_mod` |

## Milling

| Item | Value |
|---|---|
| Copper | Double-sided. Bottom: traces and pads. Top: one GND plane, cleared 0.6 mm around every hole, and the seven wire vias' pads. Along each socket and pin row the cleared rings run together into one bare strip. |
| Traces, gaps | 0.6 mm traces, 0.4 mm isolation; copper stays 0.6 mm in from the board edge. Nothing is narrower than 0.6 mm: where holes sit close together, the top plane's cleared rings run together into one bare strip. The name and the line under it are the exception: the copper between their letters is narrower, and DRC warns about it. |
| Pads | At least 2 mm, except the USB-A's four pins: 1.6 × 2.6 mm ovals, as they are only 2.0 mm apart |
| Drills | 0.8 mm (resistors, diodes, capacitor, opto socket, vias), 1.0 mm (sockets, pin rows, headers, USB-A pins), 1.7 mm (MIDI jack), 2.3 mm (USB-A tabs), 3.2 mm (mounting holes) |
| Files | `gerber/main_board-B_Cu.gbl`, `gerber/main_board-F_Cu.gtl`, `gerber/main_board-Edge_Cuts.gm1`, `gerber/main_board.drl` |

- The bottom layer is drawn as seen from the top, as Gerbers always are; mirror it for milling the bottom (FlatCAM's double-sided tool does this).
- **Antenna area:** the top 13 mm of the board from 45.5 mm in from the left edge across to the right edge must be bare on **both** sides, or the Bluetooth range suffers. The Gerbers have no copper there, but isolation milling alone leaves it: clear it with the mill, or score round it and peel the copper off.
- Copper areas between traces on the bottom are GND, joined to the GND pins; isolation milling leaves them anyway.

## Assembly

1. **Seven wire vias** join GND on the two sides. Push a bit of wire through each and solder both ends. In mm from the top-left corner:
   - (2.25, 51.75), above the DAC socket's pin 1.
   - (13.75, 51.75), above the MIDI jack.
   - (30.0, 40.25), right of the capacitor.
   - (36.75, 48.5), left of the SWITCH header.
   - (42.5, 67.0), beside the left pin row's last pin (GND).
   - (84.25, 14.5), beside the right pin row's first pin (GND).
   - (93.75, 56.5), above the USB-A socket.
2. The low parts: the BAT85 diodes (band = cathode, the square pad) and R1, standing upright, and the capacitor.
3. **R2 (1k) lies flat**, its legs bent 15.24 mm apart: the three DAC lines run under it on the bottom.
4. The DIP-6 socket for the H11L1 (notch toward the top).
5. **The MIDI IN jack before the DAC socket**: it sits under the DAC board.
6. The 1 × 6 female socket for the DAC, the two 1 × 22 female sockets for the dev board, the two rows of male pins, and the headers. Plug the dev board and the DAC board into their sockets while soldering, so they line up.
7. The USB-A socket. Its GND pin and shell tabs join the GND copper solidly, not by thin spokes, so they take a little longer to heat.

The dev board stands about 11 mm up on its sockets, so the M3 screw under its middle goes in before the dev board does.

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
| J6 | 1 × 22 male pin header | Pins for the panel, left row |
| J7 | 1 × 18 male pin header | Pins for the panel, right row |
| — | MTS-202 toggle switch (DPDT ON-ON) | On the case, with 4 female Dupont leads |

`main_board_BOM.csv` has the same list from the schematic.

## Files

| Path | What it is |
|---|---|
| `kicad/` | The KiCad project: open `main_board.kicad_pro`. `main_board.kicad_dru` allows the USB-A pins' narrow copper ring. |
| `generator/` | The Python that writes the board and schematic from `generator/design.py`, adapted from the panel hub's |
| `build.sh` | Ran the generator, checked the schematic (ERC) and board (DRC), and wrote the milling files, schematic PDF, parts list and pictures. No longer to be run: see below. |
| `gerber/` | Milling files |
| `main_board_schematic.pdf`, `main_board_BOM.csv` | Schematic and parts list |

The board has been edited by hand in KiCad since: the name, the line under it and a logo are milled out of the top plane, the logo as rule areas that keep the fill out, under the dev board. `build.sh` writes the board again from scratch and would undo that, so the KiCad board is the design now. After changing it, export the milling files from KiCad (File → Fabrication Outputs → Gerbers, then Drill Files, with the F.Cu, B.Cu and Edge.Cuts layers, into `gerber/`).

## Ordering one made

These boards are milled at home, but anyone without a mill can have one made and assembled by JLCPCB or PCBWay from the files in `fab/`.

| Path | What it is |
|---|---|
| `fab/kicad/` | A copy of the board for the board houses. The MIDI jack is a BOOMELE PJ-307C, which they stock, with the tracks under it moved; the USB-A is the Molex 67643; the H11L1 is soldered in without a socket. Changes to the milled board have to be copied over by hand. |
| `fab/parts.csv` | Every part, with its LCSC and maker part numbers |
| `fab/make_fab.sh` | Exports the Gerbers, drill files, and each house's BOM and placement file from `fab/kicad/` |
| `fab/main_board_gerbers.zip` | The file to upload |
| `fab/jlcpcb_BOM.csv`, `fab/jlcpcb_CPL.csv` | For JLCPCB |
| `fab/pcbway_BOM.csv`, `fab/pcbway_centroid.csv` | For PCBWay |

The ESP32-S3 dev board and the GY-PCM5102 board plug in afterwards.
