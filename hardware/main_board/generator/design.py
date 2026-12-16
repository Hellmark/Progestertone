# The one description of the main board (v2), for both the schematic and the PCB.
#
# Board: 100 x 70 mm, landscape, y down. The dev board sits on the right in two
# 1 x 22 female sockets, its USB-C ports at the bottom edge and its antenna at
# the top, over bare board. The panel (four KY-040 encoders, the screen, two
# buttons) plugs straight into headers beside the sockets on Dupont
# leads; v1 had rows of pins there and a separate panel hub board.
#
# Left of the dev board: the TRS MIDI in jack on the left edge with its H11L1
# circuit beside it, the GY-PCM5102 DAC board along the bottom edge with its jack
# facing out, the mode switch's header, and the left row's panel headers. Right
# of the dev board: the right row's panel headers and, on the bottom edge, the
# USB-A socket for a keyboard, on GPIO19/20. Its 5 V comes from the mode
# switch's second pole, which is wired between the two switch headers (5 V is
# on the left row, and no trace can cross the socket rows), so the keyboard is
# powered only in host mode.
#
# The top left is bare for the progesterone molecule, milled out of the top
# plane. It came from the v1 panel hub and was rearranged in KiCad; the
# generator does not draw it.
#
# Milled, double-sided, unplated: every pad is on the bottom only, the top is
# one GND plane, and vias are wires pushed through and soldered on both sides.
#
# The USB-A socket's footprint is the common one (Molex 67643 layout), which
# the drawing of the sockets bought (91-US01-112) matches.

BOARD_W, BOARD_H = 100.0, 70.0

# Milling rules (as the HRT, The_SynthNES and panel hub boards)
TRACK_W, CLEARANCE = 0.6, 0.4
PAD_D = 2.0                     # every pad at least this, except where PAD_SIZE says
VIA_D, VIA_DRILL = 2.0, 0.8     # a wire through, soldered both sides
EDGE_CLEAR = 0.6
HOLE_CLEAR = 0.6                # copper on the plane side keeps this far from any hole

P = 2.54
HDR = 'Connector_PinHeader_2.54mm:PinHeader_1x{:02d}_P2.54mm_Vertical'

# Dev board (as HRT's carrier: rows 25.4 mm apart, confirmed on the board)
DEV_W, DEV_L, DEV_ANT, DEV_PINS = 28.0, 57.0, 6.0, 22
DEV_ROW_SPACING = 25.4
DEV_X = 63.5                                    # centre
DEV_Y = BOARD_H - 0.5 - DEV_L / 2               # USB end 0.5 mm in from the bottom edge
ROW_L, ROW_R = DEV_X - DEV_ROW_SPACING / 2, DEV_X + DEV_ROW_SPACING / 2
PIN_Y0 = DEV_Y - (DEV_PINS - 1) * P / 2         # pin 1 and pin 23, at the antenna end
def pin_y(i): return PIN_Y0 + i * P             # i = 0 .. 21 along a row

# Antenna: no copper on either layer, no tracks, no vias (x0, y0, x1, y1)
ANT_TOP = DEV_Y - DEV_L / 2                     # dev board PCB's top edge
KEEPOUT = (DEV_X - DEV_W / 2 - 4.0, 0.0, BOARD_W, ANT_TOP + 0.5)

# Dev board pins (pads 1-22 the left row, 23-44 the right row, both from the antenna end)
J1_NAMES = ['3V3', '3V3', 'RST', 'IO4', 'IO5', 'IO6', 'IO7', 'IO15', 'IO16', 'IO17', 'IO18', 'IO8',
            'IO3', 'IO46', 'IO9', 'IO10', 'IO11', 'IO12', 'IO13', 'IO14', '5VIN', 'GND']
J2_NAMES = ['GND', 'TX', 'RX', 'IO1', 'IO2', 'IO42', 'IO41', 'IO40', 'IO39', 'IO38', 'IO37', 'IO36',
            'IO35', 'IO0', 'IO45', 'IO48', 'IO47', 'IO21', 'IO20', 'IO19', 'GND', 'GND']
DEV_PIN_NAMES = {i + 1: n for i, n in enumerate(J1_NAMES)}
DEV_PIN_NAMES.update({i + 23: n for i, n in enumerate(J2_NAMES)})

# The synth's own pins (the firmware's defaults) get named nets.
FUNC = {'3V3': '+3V3', '5VIN': '+5V', 'GND': 'GND', 'IO15': 'DAC_BCK', 'IO16': 'DAC_DIN', 'IO17': 'DAC_LCK',
        'IO18': 'MIDI_RX', 'IO8': 'USB_MODE', 'IO20': 'USB_D+', 'IO19': 'USB_D-'}
def dev_net(pad): n = DEV_PIN_NAMES[pad]; return FUNC.get(n, n)

# The panel's pins (the firmware's defaults, as on the v1 panel hub), named after themselves. Only these
# and the synth's own pins are joined to anything; the rest of the dev board's
# pins are left open.
PANEL = {'ENC1': ('IO9', 'IO10', 'IO11'), 'ENC2': ('IO12', 'IO13', 'IO14'),
         'ENC3': ('IO42', 'IO41', 'IO40'), 'ENC4': ('IO39', 'IO38', 'IO47'),
         'SCK': 'IO2', 'SDA': 'IO1', 'DC': 'IO21', 'BTN1': 'IO45', 'BTN2': 'IO46'}
USED = set(FUNC.values()) | {n for v in PANEL.values() for n in ((v,) if isinstance(v, str) else v)}

# USB-A socket, opening down. Pin 1 position; the stock footprint puts the
# board edge 9.27 mm in front of the pins, so the shell's front stands 3.7 mm proud.
USB_X, USB_Y = 86.7, BOARD_H - 9.27

FP_R = 'Resistor_THT:R_Axial_DIN0207_L6.3mm_D2.5mm_P2.54mm_Vertical'
FP_D = 'Diode_THT:D_DO-34_SOD68_P2.54mm_Vertical_AnodeUp'
FP_R2 = 'Resistor_THT:R_Axial_DIN0207_L6.3mm_D2.5mm_P15.24mm_Horizontal'

# The MIDI in circuit as on HRT's carrier, moved as one block, except that the
# H11L1 runs on 5 V (it takes 3 to 15 V; its output is open-collector, still
# pulled up to 3.3 V). The pull-up R2 lies flat with its legs 15.24 mm apart,
# and the DAC's three lines pass under it: it is the only way from the left
# row's top (3V3) to the MIDI circuit that doesn't cross them.
MX, MY = 10.0, 9.0
def m(x, y): return (x + MX, y + MY)
R2_X = 34.0
W1_X = 37.5                     # the wire link taking 3.3 V over the DAC lines to ENC 1 and 2

# The panel. 3.3 V is on the dev board's left row only, and nothing can cross a
# socket row, so the left side's panel headers get it under the DAC lines
# through a wire link (W1), and the right side's from the left over one Dupont
# lead (3V3 OUT to 3V3 IN). The KY-040s' pull-ups need it; the screen too.
# ST7789: CS to GND and RST to 3.3 V here (the firmware resets it by command).
def hdr(n, value, pinmap, p1, p2):
    """A male pin header, pin 1 at p1 and pin 2 at p2 (a single pin: at p1)."""
    place = ('pads', p1, p2) if p2 else ('at', p1[0], p1[1], 0)
    return ('Connector_Generic:Conn_01x%02d' % n, value, HDR.format(n), pinmap, place)
E = PANEL
def enc(name, p3v): return {1: E[name][0], 2: E[name][1], 3: E[name][2], 4: p3v, 5: 'GND'}
XL1, XL2 = ROW_L - 2 * P, ROW_L - 3 * P         # left: horizontal headers, pin 1 by the row
XR1, XR2 = ROW_R + 3 * P, ROW_R + 6 * P         # right: two columns
# ref: (symbol, value, footprint, {pad: net}, placement)
# placement: ('at', x, y, rot) footprint origin, or ('pads', pad 1 xy, pad 2 xy)
COMP = {
 'U1': ('progestertone:ESP32-S3_DevKit', 'ESP32-S3 N16R8 dev board', 'progestertone:ESP32-S3_DevKit_Socket',
        {pad: dev_net(pad) for pad in range(1, 2 * DEV_PINS + 1) if dev_net(pad) in USED}, ('at', DEV_X, DEV_Y, 0)),
 # MIDI in: diode bridge -> 220R -> H11L1 LED; output pulled up to 3V3, to GPIO18. Sleeve open (MIDI spec).
 # The jack faces the bottom edge, under the DAC board (it stands about 11 mm up on its socket).
 'J1': ('Connector_Audio:AudioJack3_SwitchTR', 'MIDI IN', 'progestertone:Jack_3.5mm_PJ-307_5pin',
        {'T': 'IN_T', 'R': 'IN_R'}, ('at', 14.0, BOARD_H - 2.0, 0)),
 'D1': ('Device:D_Schottky', 'BAT85', FP_D, {1: 'LED_P', 2: 'IN_T'}, ('pads', m(10.0, 25.0), m(10.0, 27.54))),
 'D2': ('Device:D_Schottky', 'BAT85', FP_D, {1: 'LED_P', 2: 'IN_R'}, ('pads', m(4.0, 25.0), m(4.0, 27.54))),
 'D3': ('Device:D_Schottky', 'BAT85', FP_D, {1: 'IN_T', 2: 'LED_N'}, ('pads', m(10.04, 39.6), m(7.5, 39.6))),
 'D4': ('Device:D_Schottky', 'BAT85', FP_D, {1: 'IN_R', 2: 'LED_N'}, ('pads', m(1.92, 33.54), m(4.46, 33.54))),
 'R1': ('Device:R', '220', FP_R, {1: 'LED_P', 2: 'LED_A'}, ('pads', m(7.0, 25.0), m(7.0, 27.54))),
 'U2': ('Isolator:H11L1', 'H11L1', 'Package_DIP:DIP-6_W7.62mm_Socket',
        {1: 'LED_A', 2: 'LED_N', 4: 'MIDI_RX', 5: 'GND', 6: '+5V'}, ('at', *m(7.0, 31.0), 0)),
 'R2': ('Device:R', '1k', FP_R2, {1: '+3V3', 2: 'MIDI_RX'}, ('pads', (R2_X, 18.5), (R2_X, 18.5 + 15.24))),
 'C1': ('Device:C', '100nF', 'Capacitor_THT:C_Disc_D3.0mm_W1.6mm_P2.50mm', {1: '+5V', 2: 'GND'},
        ('pads', m(17.5, 31.0), m(17.5, 33.5))),
 # DAC board: socket at its left end, the board lying to the right along the
 # bottom edge, its jack at the far end facing out. SCK to GND, VIN to 5 V.
 'J2': ('progestertone:GY-PCM5102', 'GY-PCM5102', 'progestertone:GY-PCM5102_Socket',
        {1: 'GND', 2: 'DAC_BCK', 3: 'DAC_DIN', 4: 'DAC_LCK', 5: 'GND', 6: '+5V'}, ('at', 2.5, BOARD_H - 14.8, 0)),
 # USB-A for a keyboard (host mode). Shield to GND.
 'J3': ('Connector:USB_A', 'USB-A', 'progestertone:USB_A_90deg',
        {1: 'VBUS_A', 2: 'USB_D-', 3: 'USB_D+', 4: 'GND', 'SH': 'GND'}, ('pads', (USB_X, USB_Y), (USB_X + 2.5, USB_Y))),
 # Mode switch (DPDT on the case). Pole 1: GPIO8 to GND = host. Pole 2: 5 V
 # (pin 3 here) to the USB-A's VBUS (J5), in the same throw.
 'J4': ('Connector_Generic:Conn_01x03', 'SWITCH', HDR.format(3), {1: 'USB_MODE', 2: 'GND', 3: '+5V'},
        ('pads', (ROW_L - 2 * P, pin_y(11)), (ROW_L - 3 * P, pin_y(11)))),
 'J5': ('Connector_Generic:Conn_01x01', 'SWITCH 5V OUT', HDR.format(1), {1: 'VBUS_A'}, ('at', 80.0, BOARD_H - 3.5, 0)),
 'H1': ('Mechanical:MountingHole', 'M3', 'MountingHole:MountingHole_3.2mm_M3', {}, ('at', 3.5, 4.0, 0)),
 'H2': ('Mechanical:MountingHole', 'M3', 'MountingHole:MountingHole_3.2mm_M3', {}, ('at', BOARD_W - 3.5, 4.0, 0)),
 'H3': ('Mechanical:MountingHole', 'M3', 'MountingHole:MountingHole_3.2mm_M3', {}, ('at', 30.5, 46.5, 0)),
 'H4': ('Mechanical:MountingHole', 'M3', 'MountingHole:MountingHole_3.2mm_M3', {}, ('at', DEV_X, DEV_Y, 0)),
 # The panel's headers: ENC 1, ENC 2 and BTN 2 lie across beside the left row,
 # the rest stand in two columns right of the right row.
 'J6': hdr(5, 'ENC 1', enc('ENC1', 'PANEL_3V3'), (XL1, pin_y(14)), (XL2, pin_y(14))),
 'J7': hdr(5, 'ENC 2', enc('ENC2', 'PANEL_3V3'), (XL1, pin_y(17)), (XL2, pin_y(17))),
 'J8': hdr(5, 'ENC 3', enc('ENC3', 'PANEL_3V3_R'), (XR1, pin_y(5)), (XR1, pin_y(6))),
 'J9': hdr(5, 'ENC 4', enc('ENC4', 'PANEL_3V3_R'), (XR2, pin_y(11)), (XR2, pin_y(12))),
 # Pins 1-4 take the OLED (GND, VDD, SCK, SDA) straight; an ST7789's lead crosses over.
 'J10': hdr(8, 'SCREEN', {1: 'GND', 2: 'PANEL_3V3_R', 3: E['SCK'], 4: E['SDA'], 5: 'PANEL_3V3_R', 6: 'PANEL_3V3_R',
                          7: 'GND', 8: E['DC']}, (XR2, pin_y(8)), (XR2, pin_y(7))),
 'J11': hdr(2, 'BTN 1', {1: E['BTN1'], 2: 'GND'}, (XR1, pin_y(14)), (XR1, pin_y(13))),
 'J12': hdr(2, 'BTN 2', {1: E['BTN2'], 2: 'GND'}, (XL1, pin_y(12.5)), (XL2, pin_y(12.5))),
 'J13': hdr(1, '3V3 OUT', {1: '+3V3'}, (XL1 - 2 * P, pin_y(0)), None),
 'J14': hdr(1, '3V3 IN', {1: 'PANEL_3V3_R'}, (XR2 + 1.5 * P, pin_y(10)), None),
 'W1': ('Jumper:Jumper_2_Bridged', 'wire link', 'progestertone:Wire_Link_P25.40mm',
        {1: '+3V3', 2: 'PANEL_3V3'}, ('pads', (W1_X, 21.0), (W1_X, 21.0 + 25.4))),
}

# The USB-A's middle pins are 2.0 mm apart: oval pads, 1.6 mm across, 2.6 mm
# long, so only 0.3 mm of ring across (main_board.kicad_dru allows it there).
# Its shell tabs keep their 2.3 mm holes, in 3.2 mm pads.
PAD_SIZE = {('J3', n): (1.6, 2.6) for n in ('1', '2', '3', '4')}
PAD_SIZE[('J3', 'SH')] = (3.2, 3.2)
# Drills kept as the part needs (the USB-A's shell tabs)
DRILL_KEEP = {('J3', 'SH')}

# Parts that sit flat on the top: a via wire's top end can't go under them.
FLAT_PARTS = ('U1', 'U2', 'J1', 'J2', 'J3', 'J4', 'J5', 'J6', 'J7', 'J8', 'J9', 'J10', 'J11', 'J12', 'J13', 'J14', 'R2', 'W1')

# Route order: the MIDI circuit first, then 3V3 to R2 and the DAC's lines
# (round the MIDI circuit and under R2, the innermost (LCK) first), the power,
# the USB-A (its 5 V comes in from below, so D+ and D- come in over the top of
# its pins), and the panel last; GND after everything, to the top plane.
PANEL_NETS = ['IO9', 'IO10', 'IO11', 'IO12', 'IO13', 'IO14', 'IO46', 'IO42', 'IO41', 'IO40', 'IO2', 'IO1',
              'IO39', 'IO38', 'IO47', 'IO45', 'PANEL_3V3_R', 'IO21', 'PANEL_3V3']
ROUTE_ORDER = (PANEL_NETS[:-1] + ['LED_A', 'LED_P', 'LED_N', 'IN_R', 'IN_T', 'MIDI_RX', 'USB_MODE', '+3V3',
                'DAC_LCK', 'DAC_DIN', 'DAC_BCK', 'PANEL_3V3', '+5V', 'VBUS_A', 'USB_D+', 'USB_D-'])
