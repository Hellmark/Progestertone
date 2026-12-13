"""Writes ../kicad/panel_hub.kicad_sch from design.py. Adapted from HRT's
generator: every pin gets a short wire and a net label (or a power symbol),
so the schematic and the PCB share one netlist."""
import uuid, math
from sexpr import dump, find, unq, libsym, pins
from design import COMP, MAIN

def U(): return str(uuid.uuid4())
ROOT = U()
F = '(effects (font (size 1.27 1.27)))'
FH = '(effects (font (size 1.27 1.27)) hide)'

def get_sym(lib_id):
    lib, name = lib_id.split(':')
    return libsym(lib, name)

# ------------------------------------------------------------ placement (mm, A4 landscape, y down)
POS = {
 'J1': (60.96, 101.6),
 'J2': (139.7, 45.72), 'J3': (139.7, 81.28), 'J4': (139.7, 116.84), 'J5': (139.7, 152.4),
 'J6': (215.9, 55.88), 'J7': (215.9, 96.52), 'J8': (215.9, 116.84),
 'H1': (25.4, 160.02), 'H2': (38.1, 160.02), 'H3': (50.8, 160.02), 'H4': (63.5, 160.02),
}
STUB = 2.54
POWER_SYMS = {'GND': 'power:GND', '+3V3': 'power:+3V3'}
out = []
used = {}
pwr_n = [0]

def add_symbol(lib_id, ref, value, fp, x, y, pinnums, rot=0):
    sym = get_sym(lib_id); used[lib_id] = sym
    props = []
    for p in find(sym, 'property'):
        key = unq(p[1]); at = find(p, 'at')[0]
        if key.startswith('ki_') or key == 'Description': continue
        val = {'Reference': ref, 'Value': value, 'Footprint': fp}.get(key, unq(p[2]))
        eff = find(p, 'effects'); eff = dump(eff[0]) if eff else F
        if key not in ('Reference', 'Value'):
            eff = FH                      # KiCad 10 libraries keep "hide" outside the effects
        props.append(f'(property "{key}" "{val}" (at {x + float(at[1]):.2f} {y - float(at[2]):.2f} {at[3] if len(at) > 3 else 0}) {eff})')
    pin_s_ = ' '.join(f'(pin "{n}" (uuid {U()}))' for n in pinnums)
    bom = 'no' if lib_id == 'Mechanical:MountingHole' else 'yes'
    out.append(f'(symbol (lib_id "{lib_id}") (at {x:.2f} {y:.2f} {rot}) (unit 1) (in_bom {bom}) (on_board yes) (dnp no)'
               f' (uuid {U()}) {" ".join(props)} {pin_s_}'
               f' (instances (project "panel_hub" (path "/{ROOT}" (reference "{ref}") (unit 1)))))')

ROT = {'GND': {(1, 0): 90, (-1, 0): 270, (0, -1): 180, (0, 1): 0},
       '+3V3': {(1, 0): 270, (-1, 0): 90, (0, -1): 0, (0, 1): 180}}
def add_power(net, x, y, o=None):
    pwr_n[0] += 1
    rot = ROT[net][o] if (o and net in ROT) else 0
    add_symbol(POWER_SYMS.get(net, 'power:PWR_FLAG'), f'#PWR{pwr_n[0]:02d}', net if net in POWER_SYMS else 'PWR_FLAG',
               '', x, y, ['1'], rot)

def wire(x1, y1, x2, y2):
    out.append(f'(wire (pts (xy {x1:.2f} {y1:.2f}) (xy {x2:.2f} {y2:.2f})) (stroke (width 0) (type default)) (uuid {U()}))')

def label(net, x, y, ox, oy):
    ang = {(1, 0): 0, (-1, 0): 180, (0, -1): 90, (0, 1): 270}[(ox, oy)]
    # global labels: their net names carry no sheet prefix, so they match the PCB's
    out.append(f'(global_label "{net}" (shape passive) (at {x:.2f} {y:.2f} {ang}) (fields_autoplaced yes)'
               f' (effects (font (size 1.27 1.27)) (justify {"left" if ang in (0, 90) else "right"})) (uuid {U()})'
               f' (property "Intersheetrefs" "${{INTERSHEET_REFS}}" (at {x:.2f} {y:.2f} 0) {FH}))')

for ref, (lib_id, value, fp, pinmap, _) in COMP.items():
    x, y = POS[ref]
    sym = get_sym(lib_id); pl = pins(sym)
    add_symbol(lib_id, ref, value, fp, x, y, [p['num'] for p in pl])
    for p in pl:
        px, py = x + p['x'], y - p['y']
        r = math.radians(p['rot']); ox, oy = round(-math.cos(r)), round(math.sin(r))
        net = pinmap.get(int(p['num'])) if p['num'].isdigit() else None
        if not net:
            raise SystemExit(f'{ref} pin {p["num"]} has no net')
        ex, ey = px + ox * STUB, py + oy * STUB
        wire(px, py, ex, ey)
        if net in POWER_SYMS:
            add_power(net, ex, ey, (ox, oy))
        else:
            label(net, ex, ey, ox, oy)

# Nothing on the board drives 3V3 or GND (the dev board does, through J1): mark both as driven
for i, net in enumerate(('+3V3', 'GND')):
    fx, fy = 101.6 + i * 12.7, 152.4
    add_power('PWR_FLAG', fx, fy); wire(fx, fy, fx, fy + 5.08); add_power(net, fx, fy + 5.08, (0, 1))

pin_list = [f'{i + 1} {label}' for i, (_, label) in enumerate(MAIN)]
notes = [
 (20.32, 25.4, 'J1 to the dev board, pin by pin (Dupont leads):'),
 (20.32, 29.21, ', '.join(pin_list[:11]) + ','),
 (20.32, 33.02, ', '.join(pin_list[11:])),
 (114.3, 25.4, 'J2-J5: KY-040 modules, in their own pin order CLK DT SW + GND. On 3.3 V, not 5 V.'),
 (190.5, 35.56, 'J6: an OLED takes pins 1-4 (GND VDD SCK SDA),'),
 (190.5, 39.37, 'an ST7789 all 8 (GND VCC CLK DIN DC CS RST BL).'),
 (190.5, 85.09, 'J7, J8: buttons to GND, for later.'),
 (20.32, 190.5, 'Milled board: pads on the bottom only, GND plane on top, wire vias join GND between the layers.'),
]
for (x, y, t) in notes:
    out.append(f'(text "{t}" (at {x} {y} 0) (effects (font (size 1.27 1.27)) (justify left bottom)) (uuid {U()}))')

libs = []
for lib_id, sym in used.items():
    s = list(sym); s[1] = f'"{lib_id}"'
    libs.append(dump(s))
doc = (f'(kicad_sch (version 20230121) (generator eeschema) (uuid {ROOT}) (paper "A4")\n'
       f'  (title_block (title "Progestertone panel hub") (date "2026-12-13") (rev "1")'
       f' (comment 1 "Screen, four encoders and two buttons to the dev board") (comment 2 "70 x 50 mm, milled double-sided, all through-hole"))\n'
       f'  (lib_symbols\n    ' + '\n    '.join(libs) + '\n  )\n  '
       + '\n  '.join(out) +
       f'\n  (sheet_instances (path "/" (page "1")))\n)\n')
open('../kicad/panel_hub.kicad_sch', 'w').write(doc)
print('symbols placed:', sum(1 for o in out if o.startswith('(symbol')))
