# Progestertone case

A 3D-printed case for the [main board](../main_board/README.md), styled after a 1970s video terminal (the Lear Siegler ADM-3A): a cream shell with the screen set deep in its face and the four encoders on the sloping keyboard deck, on a dark plinth that carries the board and the rear connector panel. Outside size: 110 × 142 × 96 mm.

There is also a second, simpler shell to choose instead: a [wedge](#wedge-case) like a desktop synth, on the same tray and with the same screen plates.

**First draft, not printed yet.** Several sizes are not measured yet; see [Still to measure](#still-to-measure).

| Front | Back |
|---|---|
| ![The case from the front](case_front.png) | ![The case from the back](case_back.png) |

## Parts

| Part | File | Print | Color |
|---|---|---|---|
| Shell | `Progestertone_case_shell.stl` | Upright on its open bottom, with supports inside (under the deck, the top and the screen surround) | Cream |
| Tray | `Progestertone_case_tray.stl` | Floor down, no supports | Dark grey |
| Screen plate, OLED | `Progestertone_case_plate_oled.stl` | Face down | Black |

The board screws to the tray, and the shell drops over it. The tray's rear panel stands up inside the shell's back wall, and the shell's lower back is open to show it, recessed 2.4 mm. A rim on the tray locates the shell. Every wall is 2.4 mm.

## Screws

All screws are self-tapping: M3 into 2.5 mm pilot holes, M2 into 1.6 mm ones.

| Where | How many | Screw | Goes |
|---|---|---|---|
| Board to tray | 3 | M3 × 6 | Down through H1, H2 and H3 into the tray's standoffs |
| Shell to tray, front | 2 | M3 × 16 | Up through the plinth (counterbored) into bosses under the deck |
| Shell to tray, back | 2 | M3 × 8 | In through the shell's back wall into blocks on the rear panel |
| Screen plate to surround | 4 | M3 × 6 | From inside, through the plate into the back of the screen surround |
| Encoders to deck | 8 | M2 × 5 | Up through each HW-040's two holes into the posts under the deck |
| OLED to screen plate | 4 | M2 × 4 | Through the module's corner holes into the plate's standoffs |

## Encoders

The encoders are HW-040 modules (the KY-040 board): a 26 × 18.5 mm board with an EC11 encoder whose collar has no thread, so they can't hang from a nut. Each one screws instead to two posts under the deck (Ø3.8 × 4.5 mm, square to the deck, which slopes 5.7°), through the two 2.5 mm holes along one long edge, with M2 screws from below. The posts are as tall as the encoder from the board's top to the top of its metal frame, so the frame presses against the underside of the deck, and the Ø7 collar comes up through a Ø7.6 hole and stands 4.85 mm proud. Each module lies with its header pointing back, so a module and its Dupont plug run about 31 mm behind its shaft. The four modules sit side by side, 2 mm apart, which staggers the two rows by 20.5 mm, like a keyboard's rows:

| Encoder | x (from center) | From the front edge |
|---|---|---|
| ENC 1, top left | −30.75 | 38 |
| ENC 2, top right | +10.25 | 38 |
| ENC 3, bottom left | −10.25 | 16 |
| ENC 4, bottom right | +30.75 | 16 |

x is seen from the front, positive to the right. Every module has its holes on the right. The top row's plugs reach back under the screen surround, 3.9 mm below it, and end about 69 mm from the front, 4 mm short of the dev board's antenna end.

The HW-040, measured (shaft at the origin, header pointing back):

| | |
|---|---|
| Board | 26 × 18.5 mm; 10 mm from the shaft to the end without the header, 16 to the header end; 8 mm to the long edge without holes |
| Holes | 2.5 mm, 13.5 mm apart (11 mm between their edges); 8.4 mm to the side of the shaft, 5.6 mm toward the front and 7.9 mm toward the header (the last three from a photo) |
| Encoder | 4.5 mm from the board's top to the top of the frame; the Ø7 collar 7.25 mm above the frame, the shaft 16 mm |
| Header | Pins 4.5 mm past the board's edge |

![The encoders from below, with the tray and the board hidden](case_encoders_below.png)

## Screen

As on the ADM-3A, the screen sits at the back of a deep surround whose walls curve: they roll in steeply from the face, then run back to the screen at a gentler slope, so it reads as a soft cowl rather than a flat bevel. The screen itself is cushion-shaped like a picture tube's face:

| | |
|---|---|
| Opening in the face | 98 × 46 mm, 8 mm corners |
| Screen, 10 mm behind the face | About 88 × 31 mm, sides bowed out 1 mm, 6 mm corners |
| Walls | Curved: about 60° from the screen's axis at the face, easing to about 36° at the top and 20 to 25° at the sides and the bottom further back (the top stays steep enough to print without support) |
| Screen plate | 104 × 48 × 2 mm, screwed to the back of the surround: M3 into 2.5 mm pilots 5 mm deep, 3.4 mm from the surround at the closest |

The surround is solid behind the face, and the screen is the black face of the plate showing through it. Each kind of screen gets a plate of its own, so the case takes another screen by printing a new plate. The first plate is for the 0.96" OLED: a 23 × 12.5 mm window over its display, centered in the screen, and four 2.5 mm standoffs on its back for the module's M2 holes.

## Rear panel

Seen from behind, left to right:

| Opening | Size | Center height above the table |
|---|---|---|
| MIDI in (TRS) | Ø9 | 12.1 |
| DAC audio out | Ø9 | 24.7 |
| USB-C, both ports | 24.56 × 7, 2.5 mm corners | 23.3 |
| USB-A, keyboard | 17 × 10, 1.5 mm corners | 12.6 |
| Mode switch (MTS-202) | Ø6.4 | 29.0, above the USB-A |

The switch sits above the USB-A socket whose 5 V it switches. The gap between the DAC jack and the USB-C ports is taken by the ENC 1 and ENC 2 plugs inside. The board's top is 9.1 mm above the table, on 5 mm standoffs.

## Wedge case

The wedge is a plain box whose top slopes up toward the back (13.5°), with the four encoders in a row along the front of the slope and the screen behind them. It drops onto the same tray as the terminal shell, screws to it the same way, and takes the same screen plates, so only the shell is printed differently. Outside size: 110 × 142 × 60 mm, 28 mm tall at the front.

| Front | Back |
|---|---|
| ![The wedge from the front](wedge_front.png) | ![The wedge from the back](wedge_back.png) |

| Part | File | Print | Color |
|---|---|---|---|
| Wedge shell | `Progestertone_wedge_shell.stl` | Upright on its open bottom, with supports inside (under the slope and the screen block) | Cream |
| Tray, screen plate | As for the terminal | | |

Measured along the slope from its front edge:

| What | Where | Notes |
|---|---|---|
| Encoders, ENC 1 to ENC 4 from left to right | 18 mm, at x −30.75, −10.25, +10.25, +30.75 | 20.5 mm apart; posts, holes and screws as on the terminal's deck; the plugs end 49 mm up the slope |
| Screen window | 57 to 91 mm, 72 × 34 mm, 4 mm corners | Its edge rounded 2 mm; big enough for a 2" ST7789 |
| Screen block | 53 to 101 mm, 5 mm thick under the top | The plate screws to its underside (M3 × 6 into 2.5 mm pilots), 7.4 mm below the top |

The slope rises to 62 mm at the back so the OLED clears what is under it: 6.6 mm to the dev board and 7.5 mm to a Dupont plug on the 3V3 OUT pin (J13). Mount the OLED with its header toward the front, so its plug hangs down in front of the main board (4 mm clear of it) instead of over the dev board, and turn on "Screen: turn the picture upside down" in menuconfig.

![The wedge from below, with the tray and the board hidden](wedge_inside.png)

## Still to measure

| What | Assumed | Changes |
|---|---|---|
| HW-040: where the two holes sit along the board | Read off a photo, ±0.5 mm | The posts (the screws have 0.25 mm of play) |
| 0.96" OLED: hole spacing, display position, glass thickness | 23.3 × 23.8 mm, display centered, standoffs 2.5 mm | The plate's window and standoffs |
| GY-PCM5102: its jack's position and height | 26.5 mm from the board's left edge, 15.6 mm above the board | The DAC opening |
| TRS jack and USB-A: center heights above the board | 3 and 3.5 mm | Their openings |
| MTS-202: body size behind the panel | 13 × 13 × 15 mm | Room above the USB-A |

## Files

| File | What it is |
|---|---|
| `Progestertone_case.sc` | The SolidCraft design. Its `Ref_` bodies stand in for the board, the dev board, the DAC, the switch and the encoders, to check clearances; they are not printed. |
| `Progestertone_case.step` | Shell, tray and OLED plate, for other CAD programs |
| `Progestertone_case_*.stl` | One file per printed part |
| `case_front.png`, `case_back.png`, `case_encoders_below.png` | The renders above |
| `Progestertone_wedge.sc`, `Progestertone_wedge.step` | The wedge's SolidCraft design (the same tray and plate, with stand-ins for the OLED and its plug too) and its STEP |
| `Progestertone_wedge_shell.stl` | The wedge shell |
| `wedge_front.png`, `wedge_back.png`, `wedge_inside.png` | The wedge's renders |
