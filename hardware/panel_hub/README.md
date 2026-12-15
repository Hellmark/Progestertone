# Panel hub board

A 70 × 50 mm board that joins the panel's parts to the dev board. The screen and the four KY-040 encoders mount on the case front by themselves; a Dupont lead runs from each to a header here, and one 21-pin header takes everything on to the dev board. The board only joins wires: it shares 3.3 V and GND out to every part, and has two headers for buttons to come later.

It is laid out for **milling on double-sided copper-clad**: everything is through-hole and soldered on the bottom, and the holes aren't plated.

| Top (GND plane) | Bottom (traces) |
|---|---|
| ![Top copper](pcb_top.png) | ![Bottom copper](pcb_bottom.png) |

Both pictures look down through the board from the top, with the labels (yellow) on both.

## Headers

| Header | Pins, from pin 1 (the square pad) | Takes |
|---|---|---|
| ENC 1 to ENC 4 | CLK, DT, SW, +, GND | A KY-040 each, in the module's own pin order, so a 5-wire Dupont lead goes straight across. ENC 1 is the top left encoder, ENC 2 top right, ENC 3 bottom left, ENC 4 bottom right. |
| SCREEN | GND, 3.3 V, CLK, DATA, DC, CS, RST, 3.3 V | The OLED on pins 1 to 4 (its GND, VDD, SCK, SDA), or an ST7789 on all 8 (its pins are in another order, so its lead crosses over: GND, VCC, CLK, DIN, DC, CS, RST, BL) |
| BTN 1, BTN 2 | Signal, GND | A button each, for later (the firmware doesn't read them yet) |
| TO DEV BOARD | See below | Dupont leads to the dev board's pins |

### To the dev board

| Pin | Dev board | Carries |
|---|---|---|
| 1 | 3V3 | 3.3 V for everything on the panel |
| 2, 3, 4 | GPIO42, 41, 40 | Encoder 3: CLK, DT, SW |
| 5, 6, 7 | GPIO9, 10, 11 | Encoder 1: CLK, DT, SW |
| 8 | GPIO2 | Screen: SCK on the OLED, CLK on the ST7789 |
| 9 | GPIO1 | Screen: SDA on the OLED, DIN on the ST7789 |
| 10, 11, 12 | GPIO21, 7, 3 | ST7789 only: DC, CS, RST |
| 13, 14 | GPIO45, 46 | Buttons 1 and 2 |
| 15, 16, 17 | GPIO12, 13, 14 | Encoder 2: CLK, DT, SW |
| 18, 19, 20 | GPIO39, 38, 47 | Encoder 4: CLK, DT, SW |
| 21 | GND | |

The GPIOs are the firmware's defaults. The numbers are also on the board, below the header. With the OLED, pins 10 to 12 can stay unwired.

- The KY-040s must run on 3.3 V, not 5 V: their pull-ups on CLK and DT go to their + pin, and the ESP32-S3's pins take 3.3 V at most.
- GPIO45 and 46 are pins the chip reads at power-up. A button to GND on each is safe there: open, as they are at power-up, is what the chip wants.

## Milling

| Item | Value |
|---|---|
| Copper | Double-sided. Bottom: traces and pads. Top: one GND plane, cleared 0.6 mm around every hole, and the six wire vias' pads; no other pads, since nothing is soldered on the top and the holes aren't plated. Along each header the cleared rings run together into one bare strip. |
| Traces, gaps | 0.6 mm traces, 0.4 mm isolation; copper stays 0.6 mm in from the board edge |
| Pads | 2 mm |
| Drills | 0.8 mm (vias), 1.0 mm (headers), 3.2 mm (mounting holes) |
| Files | `gerber/panel_hub-B_Cu.gbl`, `gerber/panel_hub-F_Cu.gtl`, `gerber/panel_hub-Edge_Cuts.gm1`, `gerber/panel_hub.drl` |

- The bottom layer is drawn as seen from the top, as Gerbers always are; mirror it for milling the bottom (FlatCAM's double-sided tool does this).
- Copper areas between traces on the bottom are GND, and the GND pins join them; isolation milling leaves them anyway.

## Assembly

1. **Six wire vias** join GND on the two sides. Push a bit of wire through each and solder both ends. In mm from the top-left corner:
   - (20.5, 5.25), above SCREEN's pin 1.
   - (45.75, 11.5), below BTN 1.
   - (52.0, 11.5), below BTN 2.
   - (57.25, 24.25), beside ENC 2's GND pin.
   - (12.5, 29.5), beside ENC 3's GND pin.
   - (61.0, 41.0), between ENC 4 and the end of TO DEV BOARD.
2. The headers: straight male pin headers, the plastic on the top, soldered on the bottom.

The four M3 holes at the corners mount it in the case.

## Parts

| Ref | Part |
|---|---|
| J1 | 1 × 21 male pin header, 2.54 mm |
| J2 to J5 | 1 × 5 male pin header, 2.54 mm |
| J6 | 1 × 8 male pin header, 2.54 mm |
| J7, J8 | 1 × 2 male pin header, 2.54 mm |

Leads: female-to-female Dupont, about 20 cm. That's one 5-wire lead per encoder, one 4-wire lead for the OLED (8-wire for an ST7789), and 21 single leads to the dev board. `panel_hub_BOM.csv` has the parts list from the schematic.

## Files

| Path | What it is |
|---|---|
| `kicad/` | The KiCad project: open `panel_hub.kicad_pro` |
| `generator/` | The Python that writes the board and schematic from `generator/design.py`, adapted from HRT's |
| `build.sh` | Ran the generator, checked the schematic (ERC) and board (DRC), and wrote the milling files, schematic PDF, parts list and pictures. No longer to be run: see below. |
| `gerber/` | Milling files |
| `panel_hub_schematic.pdf`, `panel_hub_BOM.csv` | Schematic and parts list |

The board has been edited by hand in KiCad since: the name and the progesterone molecule are milled out of the top plane. `build.sh` writes the board again from scratch and would undo that, so the KiCad board is the design now. After changing it, export the milling files from KiCad (File → Fabrication Outputs → Gerbers, then Drill Files, with the F.Cu, B.Cu and Edge.Cuts layers, into `gerber/`).

The molecule is a set of rule areas named "Logo" on F.Cu that keep the plane's copper out, so its shape is milled away like the knockout text beside it. The drawing is `logo/progesterone.svg`, at five times the board size: regular rings, every line 2.2 mm (0.44 mm on the board, a little over the 0.4 mm isolation gap), 3.0 mm of copper (0.6 mm) between any two milled lines, one wedge taper and one dash pattern. The board places it at 1:5 with ring A's center at (124.134, 135.216) on the KiCad sheet.

| Rule | Drawing | Board |
|---|---|---|
| Narrowest milled line | 2.0 mm | 0.4 mm, the isolation gap |
| Narrowest copper the plane keeps | 2.5 mm | 0.5 mm; KiCad drops anything thinner and the lines either side merge |

## Ordering one made

These boards are milled at home, but anyone without a mill can have one made by JLCPCB or PCBWay from the files in `fab/`, exported straight from the KiCad board. The houses charge a setup fee for fitting through-hole parts and a fee for each different part, so ordering bare boards and soldering the eight headers by hand may well be cheaper.

| Path | What it is |
|---|---|
| `fab/parts.csv` | The headers, with their LCSC and maker part numbers |
| `fab/make_fab.sh` | Exports the Gerbers, drill files, and each house's BOM and placement file from the board; run it again after any change |
| `fab/panel_hub_gerbers.zip` | The file to upload |
| `fab/jlcpcb_BOM.csv`, `fab/jlcpcb_CPL.csv` | For JLCPCB, to have the headers fitted |
| `fab/pcbway_BOM.csv`, `fab/pcbway_centroid.csv` | The same, for PCBWay |

The encoders, the screen and any buttons are on the case, on Dupont leads, so they aren't on the list.
