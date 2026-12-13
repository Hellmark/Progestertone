# The one description of the panel hub board, for both the schematic and the PCB.
#
# The panel's parts (the screen and four KY-040 encoders) mount on the case
# front by themselves; Dupont leads run from each to this board, and one
# 21-pin header takes everything on to the dev board. The board only joins
# wires: it shares 3.3 V and GND out to every part.
#
# Board: 70 x 50 mm, landscape, y down. The encoders' headers sit at the
# left and right edges in the panel's own order (1 top left, 2 top right,
# 3 bottom left, 4 bottom right), the screen and button headers along the
# top, the dev board header along the bottom. 3.3 V runs round the outside
# of the parts; the signals run inside it, straight down to the dev board
# header in the same order, so no two cross.
#
# Milled, double-sided, unplated: every pad is on the bottom only, the top
# is one GND plane, and vias are wires pushed through and soldered on both
# sides.

BOARD_W, BOARD_H = 70.0, 50.0

# Milling rules (as the HRT and The_SynthNES boards)
TRACK_W, CLEARANCE = 0.6, 0.4
PAD_D = 2.0                     # every pad at least this
VIA_D, VIA_DRILL = 2.0, 0.8     # a wire through, soldered both sides
EDGE_CLEAR = 0.6
HOLE_CLEAR = 0.6                # copper on the plane side keeps this far from any hole

P = 2.54
HDR = 'Connector_PinHeader_2.54mm:PinHeader_1x{:02d}_P2.54mm_Vertical'

# The dev board header, left to right: what each pin carries, and its GPIO
# (the firmware's defaults; README has the same list).
MAIN = [
    ('+3V3', '3V3'),
    ('E3_A', 'IO42'), ('E3_B', 'IO41'), ('E3_SW', 'IO40'),
    ('E1_A', 'IO9'), ('E1_B', 'IO10'), ('E1_SW', 'IO11'),
    ('SCR_CLK', 'IO2'), ('SCR_DATA', 'IO1'), ('SCR_DC', 'IO21'), ('SCR_CS', 'IO7'), ('SCR_RST', 'IO3'),
    ('BTN1', 'IO45'), ('BTN2', 'IO46'),
    ('E2_A', 'IO12'), ('E2_B', 'IO13'), ('E2_SW', 'IO14'),
    ('E4_A', 'IO39'), ('E4_B', 'IO38'), ('E4_SW', 'IO47'),
    ('GND', 'GND'),
]
MAIN_X0, MAIN_Y = 9.6, 45.0     # pin 1; the rest run right, 2.54 apart

def enc(n):
    """A KY-040's pins in the module's own order, so a 5-wire Dupont lead goes straight across."""
    return {1: f'E{n}_A', 2: f'E{n}_B', 3: f'E{n}_SW', 4: '+3V3', 5: 'GND'}

LEFT_X, RIGHT_X = 9.5, 60.5
TOP_Y = 8.5

# ref: (symbol, value, footprint, {pad: net}, placement)
# placement: ('at', x, y, rot) footprint origin, or ('pads', pad 1 xy, pad 2 xy)
COMP = {
 'J1': ('Connector_Generic:Conn_01x21', 'TO DEV BOARD', HDR.format(21),
        {i + 1: net for i, (net, _) in enumerate(MAIN)},
        ('pads', (MAIN_X0, MAIN_Y), (MAIN_X0 + P, MAIN_Y))),
 # Left column, read upward: pin 1 (CLK) at the bottom. Right column, read downward.
 'J2': ('Connector_Generic:Conn_01x05', 'ENC 1', HDR.format(5), enc(1), ('pads', (LEFT_X, 24.16), (LEFT_X, 24.16 - P))),
 'J3': ('Connector_Generic:Conn_01x05', 'ENC 2', HDR.format(5), enc(2), ('pads', (RIGHT_X, 14.0), (RIGHT_X, 14.0 + P))),
 'J4': ('Connector_Generic:Conn_01x05', 'ENC 3', HDR.format(5), enc(3), ('pads', (LEFT_X, 38.16), (LEFT_X, 38.16 - P))),
 'J5': ('Connector_Generic:Conn_01x05', 'ENC 4', HDR.format(5), enc(4), ('pads', (RIGHT_X, 28.0), (RIGHT_X, 28.0 + P))),
 # Screen: an OLED lead takes pins 1-4 (its GND VDD SCK SDA), an ST7789 lead all 8
 'J6': ('Connector_Generic:Conn_01x08', 'SCREEN', HDR.format(8),
        {1: 'GND', 2: '+3V3', 3: 'SCR_CLK', 4: 'SCR_DATA', 5: 'SCR_DC', 6: 'SCR_CS', 7: 'SCR_RST', 8: '+3V3'},
        ('pads', (20.0, TOP_Y), (20.0 + P, TOP_Y))),
 # Two buttons for later, each to GND
 'J7': ('Connector_Generic:Conn_01x02', 'BTN 1', HDR.format(2), {1: 'BTN1', 2: 'GND'}, ('pads', (43.0, TOP_Y), (43.0 + P, TOP_Y))),
 'J8': ('Connector_Generic:Conn_01x02', 'BTN 2', HDR.format(2), {1: 'BTN2', 2: 'GND'}, ('pads', (49.5, TOP_Y), (49.5 + P, TOP_Y))),
 'H1': ('Mechanical:MountingHole', 'M3', 'MountingHole:MountingHole_3.2mm_M3', {}, ('at', 3.5, 3.5, 0)),
 'H2': ('Mechanical:MountingHole', 'M3', 'MountingHole:MountingHole_3.2mm_M3', {}, ('at', BOARD_W - 3.5, 3.5, 0)),
 'H3': ('Mechanical:MountingHole', 'M3', 'MountingHole:MountingHole_3.2mm_M3', {}, ('at', 3.5, BOARD_H - 3.5, 0)),
 'H4': ('Mechanical:MountingHole', 'M3', 'MountingHole:MountingHole_3.2mm_M3', {}, ('at', BOARD_W - 3.5, BOARD_H - 3.5, 0)),
}
HEADERS = ['J1', 'J2', 'J3', 'J4', 'J5', 'J6', 'J7', 'J8']

# Signals first, in the dev board header's order, then 3.3 V round the outside; GND last, to the top plane.
ROUTE_ORDER = [net for net, _ in MAIN if net not in ('+3V3', 'GND')] + ['+3V3']
