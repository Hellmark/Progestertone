# Progestertone case

A 3D-printed case for the [main board](../main_board/README.md), styled after a 1970s video terminal (the Lear Siegler ADM-3A): a cream shell with the screen set deep in its face and the four encoders on the sloping keyboard deck, on a dark plinth that carries the board and the rear connector panel. Outside size: 110 × 150 × 96 mm.

**First draft, not printed yet.** Several sizes are not measured yet; see [Still to measure](#still-to-measure).

| Front | Back |
|---|---|
| ![The case from the front](case_front.png) | ![The case from the back](case_back.png) |

## Parts

| Part | File | Print | Color |
|---|---|---|---|
| Shell | `Progestertone_case_shell.stl` | Upright on its open bottom, with supports inside (under the deck, the top and the screen tunnel) | Cream |
| Tray | `Progestertone_case_tray.stl` | Floor down, no supports | Dark grey |
| Screen plate, OLED | `Progestertone_case_plate_oled.stl` | Face down | Black |

The board screws to the tray, and the shell drops over it. The tray's rear panel stands up inside the shell's back wall, and the shell's lower back is open to show it, recessed 2.4 mm. A rim on the tray locates the shell. Every wall is 2.4 mm.

## Screws

All M3 screws are self-tapping, into 2.5 mm pilot holes.

| Where | How many | Screw | Goes |
|---|---|---|---|
| Board to tray | 3 | M3 × 6 | Down through H1, H2 and H3 into the tray's standoffs |
| Shell to tray, front | 2 | M3 × 16 | Up through the plinth (counterbored) into bosses under the deck |
| Shell to tray, back | 2 | M3 × 8 | In through the shell's back wall into blocks on the rear panel |
| Screen plate to flange | 4 | M3 × 6 | From inside, through the plate into the flange behind the screen |
| OLED to screen plate | 4 | M2 × 4 | Through the module's corner holes into the plate's standoffs |

## Encoders

The four KY-040 modules mount by their own nuts through Ø7.4 holes in the deck, square to it (the deck slopes 5.7°). Each module lies with its header pointing back, so a module and its Dupont plug run about 52 mm behind its shaft. The four modules sit side by side, which staggers the two rows by 20.5 mm, like a keyboard's rows:

| Encoder | x (from center) | From the front edge |
|---|---|---|
| ENC 1, top left | −30.75 | 38 |
| ENC 2, top right | +10.25 | 38 |
| ENC 3, bottom left | −10.25 | 16 |
| ENC 4, bottom right | +30.75 | 16 |

x is seen from the front, positive to the right. The top row's plugs reach back under the screen hood, past the front edge of the board. The depth of 150 mm is set by them: they clear the dev board's antenna end by about 4 mm.

## Screen

As on the ADM-3A, the face rolls into the screen opening: a 5 mm round takes it from 74 × 44 mm at the face to 64 × 34 mm (4 mm corners), and the opening runs back at that size through a solid frame. The screen plate screws to the back of the flange behind it, 11.4 mm behind the face, which copies the original's deep-set tube (about 2 inches, 14 mm at this scale); nothing else needs that depth. Each kind of screen gets a plate of its own, so the case takes another screen by printing a new plate. The first plate is for the 0.96" OLED: a 23 × 12.5 mm window over its display, and four 2.5 mm standoffs for the module's M2 holes.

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

## Still to measure

| What | Assumed | Changes |
|---|---|---|
| KY-040: where the shaft sits on the module | 10 mm from the end without the header, centered across; module 32 × 19 mm | How far the plugs reach back |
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
| `case_front.png`, `case_back.png` | The renders above |
