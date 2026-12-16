"""Builds ../kicad/main_board.kicad_pcb (v2) from design.py: places the parts, routes
every signal on the bottom layer with a small grid router, joins GND to the top
plane through wire vias, and adds the pours and the antenna keep-out. Adapted
from the panel hub's generator (from HRT's, and that from The_SynthNES's) for a
milled, unplated, double-sided board.
Run fill.py afterwards (zone filling in the same process is unreliable)."""
import sys, math, heapq
import numpy as np
import pcbnew
from design import (COMP, BOARD_W, BOARD_H, ROUTE_ORDER, TRACK_W, CLEARANCE, PAD_D, VIA_D, VIA_DRILL,
                    EDGE_CLEAR, HOLE_CLEAR, KEEPOUT, FLAT_PARTS, PAD_SIZE, DRILL_KEEP, DEV_PIN_NAMES,
                    DEV_PINS, pin_y, ROW_L, ROW_R, P as PITCH, dev_net, DEV_X, DEV_Y, USB_X, USB_Y, R2_X, W1_X)

OX, OY = 100.0, 100.0          # board origin on the KiCad sheet
G = 0.25                        # router grid (mm)
CLR = CLEARANCE
MARGIN = 0.05
W = TRACK_W
VIA_COST = 40.0                 # every via is a wire to solder: avoid
FPDIR = '/usr/share/kicad/footprints/'
OUT = '../kicad/main_board.kicad_pcb'

def mm(v): return pcbnew.FromMM(v)
def P(x, y): return pcbnew.VECTOR2I(mm(OX + x), mm(OY + y))
def bx(v): return pcbnew.ToMM(v) - OX
def by(v): return pcbnew.ToMM(v) - OY

board = pcbnew.BOARD()
ds = board.GetDesignSettings()
ds.SetCopperLayerCount(2)
ds.m_TrackMinWidth = mm(W); ds.m_MinClearance = mm(CLR); ds.m_ViasMinSize = mm(VIA_D)
ds.m_HoleClearance = mm(HOLE_CLEAR); ds.m_CopperEdgeClearance = mm(EDGE_CLEAR)
ds.m_MinThroughDrill = mm(0.8)
nc = ds.m_NetSettings.GetDefaultNetclass()
nc.SetClearance(mm(CLR)); nc.SetTrackWidth(mm(W)); nc.SetViaDiameter(mm(VIA_D)); nc.SetViaDrill(mm(VIA_DRILL))

# ---------------------------------------------------------------- outline
pts = [(0, 0), (BOARD_W, 0), (BOARD_W, BOARD_H), (0, BOARD_H)]
for i in range(4):
    s = pcbnew.PCB_SHAPE(board); s.SetShape(pcbnew.SHAPE_T_SEGMENT)
    s.SetStart(P(*pts[i])); s.SetEnd(P(*pts[(i + 1) % 4])); s.SetLayer(pcbnew.Edge_Cuts); s.SetWidth(mm(0.1))
    board.Add(s)

# ---------------------------------------------------------------- nets
nets = {}
for ref, (_, _, _, pinmap, _) in COMP.items():
    for n in pinmap.values():
        if n not in nets:
            ni = pcbnew.NETINFO_ITEM(board, n); board.Add(ni); nets[n] = ni

# ---------------------------------------------------------------- footprints
def load(fpid):
    lib, name = fpid.split(':')
    path = '../kicad/progestertone.pretty' if lib == 'progestertone' else FPDIR + lib + '.pretty'
    fp = pcbnew.FootprintLoad(path, name)
    fp.SetFPID(pcbnew.LIB_ID(lib, name))
    return fp

def padpos(fp, num):
    for p in fp.Pads():
        if p.GetNumber() == str(num): return bx(p.GetPosition().x), by(p.GetPosition().y)

def drill_for(d):
    """A few standard bit sizes for the mill or drill press."""
    if d >= 3.0: return d
    if d >= 1.5: return 1.7
    if d > 0.85: return 1.0
    return 0.8

DATASHEET = {'U2': 'https://www.onsemi.com/pub/Collateral/H11L3M-D.PDF',
             'J2': 'https://www.ti.com/lit/ds/symlink/pcm5102a.pdf'}
BOTTOM = pcbnew.LSET(); BOTTOM.AddLayer(pcbnew.B_Cu); BOTTOM.AddLayer(pcbnew.B_Mask)
fps = {}
for ref, (libid, value, fpid, pinmap, place) in COMP.items():
    fp = load(fpid)
    for gi in list(fp.GraphicalItems()):
        if gi.GetLayer() == pcbnew.Edge_Cuts: fp.Remove(gi)
    board.Add(fp)
    fp.SetReference(ref); fp.SetValue(value)
    for p in fp.Pads():
        if p.GetAttribute() == pcbnew.PAD_ATTRIB_NPTH: continue
        p.SetLayerSet(BOTTOM)                      # soldered on the bottom only; holes aren't plated
        # KiCad still gives a through-hole pad copper on every layer: drop it
        # wherever the pad joins nothing, so the top keeps only the plane, cleared round the hole
        p.SetUnconnectedLayerMode(pcbnew.UNCONNECTED_LAYER_MODE_REMOVE_ALL)
        sz = p.GetSize(pcbnew.B_Cu)
        if (ref, p.GetNumber()) in PAD_SIZE:
            w, h = PAD_SIZE[(ref, p.GetNumber())]
            p.SetShape(pcbnew.B_Cu, pcbnew.PAD_SHAPE_OVAL if w != h else pcbnew.PAD_SHAPE_CIRCLE)
            p.SetSize(pcbnew.B_Cu, pcbnew.VECTOR2I(mm(w), mm(h)))
        elif pcbnew.ToMM(sz.x) < PAD_D or pcbnew.ToMM(sz.y) < PAD_D:
            p.SetSize(pcbnew.B_Cu, pcbnew.VECTOR2I(max(sz.x, mm(PAD_D)), max(sz.y, mm(PAD_D))))
        if (ref, p.GetNumber()) not in DRILL_KEEP:
            d = pcbnew.ToMM(p.GetDrillSize().x)
            p.SetDrillSize(pcbnew.VECTOR2I(mm(drill_for(d)), mm(drill_for(d))))
    if ref in DATASHEET:
        fp.SetField('Datasheet', DATASHEET[ref])
    if place[0] == 'at':
        fp.SetPosition(P(place[1], place[2])); fp.SetOrientationDegrees(place[3])
    elif place[0] == 'pads':
        (x1, y1), (x2, y2) = place[1], place[2]
        for ang in (0, 90, 180, 270):
            fp.SetOrientationDegrees(ang); fp.SetPosition(P(x1, y1))
            px, py = padpos(fp, 1); fp.SetPosition(P(x1 + (x1 - px), y1 + (y1 - py)))
            qx, qy = padpos(fp, 2)
            if abs(qx - x2) < 0.05 and abs(qy - y2) < 0.05: break
        else:
            sys.exit(f'{ref}: cannot orient pads to {place}')
    for p in fp.Pads():
        n = pinmap.get(p.GetNumber()) or pinmap.get(int(p.GetNumber()) if p.GetNumber().isdigit() else None)
        if n: p.SetNet(nets[n])
    fps[ref] = fp

# Pads left open on purpose (the jack's sleeve and switch contacts, the H11L1's
# pin 3) get nets of their own, named as KiCad names them from the schematic.
for ref, fp in fps.items():
    for p in fp.Pads():
        if p.GetNetCode() == 0 and p.GetAttribute() != pcbnew.PAD_ATTRIB_NPTH:
            if ref not in ('J1', 'U2', 'U1'):
                sys.exit(f'{ref} pad {p.GetNumber()} has no net')
            # KiCad puts a named pin's name in the net name (the dev board's pins are named)
            pin = DEV_PIN_NAMES[int(p.GetNumber())] + '-' if ref == 'U1' else ''
            name = f'unconnected-({ref}-{pin}Pad{p.GetNumber()})'
            ni = pcbnew.NETINFO_ITEM(board, name); board.Add(ni); p.SetNet(ni)

# The USB-A's two shell tabs (both SH) are joined through the shell: tell KiCad,
# so the checks don't ask for a second connection on the board.
fps['J3'].SetDuplicatePadNumbersAreJumpers(True)
# Its GND pin and tabs join the bottom GND copper solidly, not by thermal
# spokes: the track between them bends inside a tab's spoke gap, and the copper
# there would come out narrower than a track.
for p in list(fps['J3'].Pads()) + [q for q in fps['U2'].Pads() if q.GetNumber() == '5']:
    if p.GetNetname() == 'GND':
        p.SetLocalZoneConnection(pcbnew.ZONE_CONNECTION_FULL)

# ---------------------------------------------------------------- router (bottom layer = 1)
NX, NY = int(round(BOARD_W / G)) + 1, int(round(BOARD_H / G)) + 1
XS = np.arange(NX) * G; YS = np.arange(NY) * G
LAYERS = [pcbnew.F_Cu, pcbnew.B_Cu]

padtag = {}
items = []   # (net, layers, kind, geom)
for fp in fps.values():
    for p in fp.Pads():
        bb = p.GetBoundingBox()
        x0, y0, x1, y1 = bx(bb.GetX()), by(bb.GetY()), bx(bb.GetRight()), by(bb.GetBottom())
        if p.GetAttribute() == pcbnew.PAD_ATTRIB_NPTH:
            items.append((f'_hole_{id(p)}', {0, 1}, 'circle', (x0, y0, x1, y1))); continue
        circ = p.GetShape(pcbnew.B_Cu) == pcbnew.PAD_SHAPE_CIRCLE
        # the copper is on the bottom; the hole goes through the top plane too
        items.append((p.GetNetname() or f'_nc_{id(p)}', {1}, 'circle' if circ else 'rect', (x0, y0, x1, y1)))
        padtag[len(items) - 1] = (fp.GetReference(), p.GetNumber())
        cx, cy, r = (x0 + x1) / 2, (y0 + y1) / 2, pcbnew.ToMM(p.GetDrillSize().x) / 2 + HOLE_CLEAR - CLR
        items.append((f'_hole_{id(p)}', {0}, 'circle', (cx - r, cy - r, cx + r, cy + r)))

def dist_field(kind, g, ix0, ix1, iy0, iy1):
    X, Y = np.meshgrid(XS[ix0:ix1], YS[iy0:iy1], indexing='ij')
    if kind == 'circle':
        x0, y0, x1, y1 = g; cx, cy, r = (x0 + x1) / 2, (y0 + y1) / 2, (x1 - x0) / 2
        return np.hypot(X - cx, Y - cy) - r
    if kind == 'rect':
        x0, y0, x1, y1 = g
        dx = np.maximum(np.maximum(x0 - X, X - x1), 0); dy = np.maximum(np.maximum(y0 - Y, Y - y1), 0)
        return np.hypot(dx, dy)
    if kind == 'seg':
        (ax, ay, bx_, by_, w) = g
        vx, vy = bx_ - ax, by_ - ay; L2 = vx * vx + vy * vy or 1e-9
        t = np.clip(((X - ax) * vx + (Y - ay) * vy) / L2, 0, 1)
        return np.hypot(X - (ax + t * vx), Y - (ay + t * vy)) - w / 2
    if kind == 'via':
        cx, cy, d = g
        return np.hypot(X - cx, Y - cy) - d / 2

def item_bbox(kind, g, infl):
    if kind in ('circle', 'rect'): x0, y0, x1, y1 = g
    elif kind == 'seg': x0, x1 = sorted((g[0], g[2])); y0, y1 = sorted((g[1], g[3])); infl += g[4]
    else: x0, x1, y0, y1 = g[0], g[0], g[1], g[1]; infl += g[2]
    ix0 = max(0, int((x0 - infl) / G) - 1); ix1 = min(NX, int((x1 + infl) / G) + 2)
    iy0 = max(0, int((y0 - infl) / G) - 1); iy1 = min(NY, int((y1 + infl) / G) + 2)
    return ix0, ix1, iy0, iy1

def blocked_for(net, infl):
    B = np.zeros((2, NX, NY), bool)
    e = int(math.ceil((EDGE_CLEAR + infl - CLR) / G))
    B[:, :e, :] = B[:, -e:, :] = True; B[:, :, :e] = B[:, :, -e:] = True
    kx0, ky0, kx1, ky1 = KEEPOUT
    B[:, max(0, int((kx0 - infl) / G)):int((kx1 + infl) / G) + 1, max(0, int((ky0 - infl) / G)):int((ky1 + infl) / G) + 1] = True
    for (n, lays, kind, g) in items:
        if n == net: continue
        ix0, ix1, iy0, iy1 = item_bbox(kind, g, infl)
        m = dist_field(kind, g, ix0, ix1, iy0, iy1) < infl
        for l in lays: B[l, ix0:ix1, iy0:iy1] |= m
    return B

def pad_cells(idx):
    n, lays, kind, g = items[idx]
    x0, y0, x1, y1 = g; cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
    r = min(x1 - x0, y1 - y0) / 2 - 0.2
    cells = set()
    for ix in range(int((cx - r) / G), int((cx + r) / G) + 2):
        for iy in range(int((cy - r) / G), int((cy + r) / G) + 2):
            inside = (math.hypot(ix * G - cx, iy * G - cy) <= r) if kind == 'circle' else \
                     (abs(ix * G - cx) <= r and abs(iy * G - cy) <= r)
            if inside:
                cells.add((1, ix, iy))
    return cells

def net_pads(net):
    """One pad per (part, pad number): parts like the tactile switch have two
    pads with the same number that are joined inside the part. Keep the one
    nearest the net's other pads."""
    idxs = [idx for idx in padtag if items[idx][0] == net]
    def centre(i):
        x0, y0, x1, y1 = items[i][3]; return (x0 + x1) / 2, (y0 + y1) / 2
    groups = {}
    for i in idxs: groups.setdefault(padtag[i], []).append(i)
    out = []
    for key, g in groups.items():
        if len(g) == 1: out.append(g[0]); continue
        others = [centre(i) for i in idxs if padtag[i] != key]
        def score(i):
            cx, cy = centre(i); return min(abs(cx - ox) + abs(cy - oy) for ox, oy in others) if others else 0
        out.append(min(g, key=score))
    return out

DIRS = [(1, 0, 1.0), (-1, 0, 1.0), (0, 1, 1.0), (0, -1, 1.0), (1, 1, 1.414), (1, -1, 1.414), (-1, 1, 1.414), (-1, -1, 1.414)]

def search(starts, targets, B, via_ok=None):
    """A* on the bottom layer from starts to targets. With via_ok, a path may
    instead end on any cell where a via fits (joining the top GND plane)."""
    tl = list(targets)
    if tl:
        tx = np.array([t[1] for t in tl]); ty = np.array([t[2] for t in tl])
        def h(ix, iy): return float(np.min(np.maximum(np.abs(tx - ix), np.abs(ty - iy))))
    else:
        def h(ix, iy): return 0.0
    if via_ok is not None:
        h0 = h
        def h(ix, iy): return min(h0(ix, iy), VIA_COST) if tl else 0.0
    openh = []; gbest = {}; came = {}; tick = [0]
    def push(f, g, s, d):
        tick[0] += 1; heapq.heappush(openh, (f, g, tick[0], s, d))
    for s in starts:
        if B[s]: continue
        gbest[s] = 0; push(h(s[1], s[2]), 0.0, s, None)
    tset = set(targets)
    while openh:
        f, gc, _, s, d = heapq.heappop(openh)
        if s == 'VIA':
            path = [d]
            while path[-1] in came: path.append(came[path[-1]])
            return path[::-1], True
        if gc > gbest.get(s, 1e18): continue
        if s in tset:
            path = [s]
            while path[-1] in came: path.append(came[path[-1]])
            return path[::-1], False
        l, ix, iy = s
        if via_ok is not None and via_ok[ix, iy]:
            push(gc + VIA_COST, gc + VIA_COST, 'VIA', s)
        for dx, dy, c in DIRS:
            nx_, ny_ = ix + dx, iy + dy
            if not (0 <= nx_ < NX and 0 <= ny_ < NY) or B[l, nx_, ny_]: continue
            if dx and dy and (B[l, ix + dx, iy] or B[l, ix, iy + dy]): continue
            ncst = gc + c + (0.3 if d and d != (dx, dy) else 0)
            ns = (l, nx_, ny_)
            if ncst < gbest.get(ns, 1e18):
                gbest[ns] = ncst; came[ns] = s
                push(ncst + h(nx_, ny_), ncst, ns, (dx, dy))
    return None, False

vias_placed = []
def add_path(net, path, via_end):
    segs = []
    i = 0
    while i < len(path) - 1:
        l, x, y = path[i]
        j = i + 1
        d = (path[j][1] - x, path[j][2] - y)
        while j + 1 < len(path) and (path[j + 1][1] - path[j][1], path[j + 1][2] - path[j][2]) == d:
            j += 1
        segs.append((l, x * G, y * G, path[j][1] * G, path[j][2] * G)); i = j
    # A path ends on a grid cell somewhere inside a pad: carry it on to the pad's
    # centre so the joint is a full track width wide. KiCad also needs it: a pad
    # whose copper is dropped on unconnected layers counts a track as joined only
    # if it reaches the hole, and a track ending in a square pad's corner doesn't.
    def pad_centre(x, y):
        for i in padtag:
            n, _, kind, (px0, py0, px1, py1) = items[i]
            if n != net: continue
            cx, cy = (px0 + px1) / 2, (py0 + py1) / 2
            inside = (px0 - 0.05 <= x <= px1 + 0.05 and py0 - 0.05 <= y <= py1 + 0.05) if kind == 'rect' else \
                     math.hypot(x - cx, y - cy) < min(px1 - px0, py1 - py0) / 2 + 0.05
            if inside:
                return cx, cy
        return None
    if segs:
        ends = [(segs[0][0], segs[0][1], segs[0][2]), (segs[-1][0], segs[-1][3], segs[-1][4])]
        for (l, x, y) in ends:
            c = pad_centre(x, y)
            if c and (abs(c[0] - x) > 1e-6 or abs(c[1] - y) > 1e-6):
                segs.append((l, x, y, c[0], c[1]))
    for (l, x0, y0, x1, y1) in segs:
        t = pcbnew.PCB_TRACK(board); t.SetStart(P(x0, y0)); t.SetEnd(P(x1, y1)); t.SetWidth(mm(W))
        t.SetLayer(LAYERS[l]); t.SetNet(nets[net]); board.Add(t)
        items.append((net, {l}, 'seg', (x0, y0, x1, y1, W)))
    if via_end:
        _, ix, iy = path[-1]; x, y = ix * G, iy * G
        v = pcbnew.PCB_VIA(board); v.SetPosition(P(x, y)); v.SetWidth(mm(VIA_D)); v.SetDrill(mm(VIA_DRILL))
        v.SetNet(nets[net]); board.Add(v)
        items.append((net, {0, 1}, 'via', (x, y, VIA_D)))
        vias_placed.append((net, x, y))
    return set(path)

failed = []
def route_net(net):
    B = blocked_for(net, CLR + MARGIN + W / 2)
    pads = [pad_cells(i) for i in net_pads(net)]
    tree = set(pads[0]); remaining = pads[1:]
    while remaining:
        tl = np.array([(c[1], c[2]) for c in tree])
        def dmin(cs):
            a = np.array([(c[1], c[2]) for c in cs]); return np.min(np.abs(a[:, None, :] - tl[None, :, :]).sum(-1))
        remaining.sort(key=dmin)
        src = remaining.pop(0)
        path, _ = search(src, tree, B)
        if path is None:
            failed.append(net); print('FAILED', net); return
        tree |= add_path(net, path, False) | src
        B = blocked_for(net, CLR + MARGIN + W / 2)
    print('routed', net)

for net in ROUTE_ORDER:
    route_net(net)

# Parts that sit flat on the top: a via wire's top end can't go under them,
def no_via_under():
    M = np.zeros((NX, NY), bool)
    for ref in FLAT_PARTS:
        bb = fps[ref].GetBoundingBox(False)
        x0, y0, x1, y1 = bx(bb.GetX()), by(bb.GetY()), bx(bb.GetRight()), by(bb.GetBottom())
        r = VIA_D / 2
        M[max(0, int((x0 - r) / G)):int((x1 + r) / G) + 1, max(0, int((y0 - r) / G)):int((y1 + r) / G) + 1] = True
    # and not hard against the dev board's socket strips (1 mm to spare)
    for p in fps['U1'].Pads():
        x, y = bx(p.GetPosition().x), by(p.GetPosition().y)
        r = 1.27 + 1.0 + VIA_D / 2
        M[max(0, int((x - r) / G)):int((x + r) / G) + 1, max(0, int((y - 1.27 - VIA_D / 2) / G)):int((y + 1.27 + VIA_D / 2) / G) + 1] = True
    return M
NO_VIA = no_via_under()

# GND: each GND pad joins the bottom GND copper routed so far, or drops a via
# to the top plane, whichever is cheaper (a via costs VIA_COST grid steps).
gnd_tree = set()
for idx in sorted(net_pads('GND'), key=lambda i: items[i][3][1]):
    cells = pad_cells(idx)
    if cells & gnd_tree:
        continue
    B = blocked_for('GND', CLR + MARGIN + W / 2)
    BV = blocked_for('GND', CLR + MARGIN + VIA_D / 2).any(axis=0) | NO_VIA
    path, via = search(cells, gnd_tree, B, via_ok=~BV)
    if path is None:
        failed.append(f'GND {padtag[idx]}'); print('FAILED GND', padtag[idx]); continue
    gnd_tree |= add_path('GND', path, via) | cells
    print('GND', padtag[idx], 'via' if via else 'joined')
print('vias (wires to solder):', [(round(x, 2), round(y, 2)) for _, x, y in vias_placed])

# ---------------------------------------------------------------- GND pours
def zone(layers, poly, net=None, keepout=False, pads=pcbnew.ZONE_CONNECTION_THERMAL):
    z = pcbnew.ZONE(board)
    ls = pcbnew.LSET()
    for l in layers: ls.AddLayer(l)
    z.SetLayerSet(ls)
    if keepout:
        z.SetIsRuleArea(True); z.SetDoNotAllowZoneFills(True)
        z.SetDoNotAllowTracks(True); z.SetDoNotAllowVias(True); z.SetDoNotAllowPads(False); z.SetDoNotAllowFootprints(False)
    else:
        z.SetNet(nets[net]); z.SetLocalClearance(mm(CLR)); z.SetMinThickness(mm(W))
        z.SetPadConnection(pads)
        z.SetThermalReliefGap(mm(0.5)); z.SetThermalReliefSpokeWidth(mm(0.6))
        # Keep copper islands: isolation milling leaves them anyway, and clearing
        # them costs mill time for nothing at MIDI speeds.
        z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_NEVER)
    ol = z.Outline(); ol.NewOutline()
    for (x, y) in poly: ol.Append(mm(OX + x), mm(OY + y))
    board.Add(z); return z

e = EDGE_CLEAR
# The top plane joins no pad (nothing is soldered on the top): it keeps clear of every hole,
# and GND reaches it only through the wire vias.
zone([pcbnew.F_Cu], [(e, e), (BOARD_W - e, e), (BOARD_W - e, BOARD_H - e), (e, BOARD_H - e)], 'GND',
     pads=pcbnew.ZONE_CONNECTION_NONE)
zone([pcbnew.B_Cu], [(e, e), (BOARD_W - e, e), (BOARD_W - e, BOARD_H - e), (e, BOARD_H - e)], 'GND')
k = KEEPOUT
zone([pcbnew.F_Cu, pcbnew.B_Cu], [(k[0], k[1]), (k[2], k[1]), (k[2], k[3]), (k[0], k[3])], keepout=True)

# ---------------------------------------------------------------- labels (for the drawing; a milled board has no silkscreen)
def silk(t, x, y, size=1.0, layer=pcbnew.F_SilkS, rot=0):
    tx = pcbnew.PCB_TEXT(board); tx.SetText(t); tx.SetPosition(P(x, y)); tx.SetLayer(layer)
    tx.SetTextSize(pcbnew.VECTOR2I(mm(size), mm(size))); tx.SetTextThickness(mm(size * 0.15))
    tx.SetTextAngleDegrees(rot); tx.SetMirrored(layer == pcbnew.B_SilkS); board.Add(tx)

for ref, fp in fps.items():
    fp.Reference().SetVisible(False)
    fp.Value().SetVisible(False)
    for t in list(fp.GraphicalItems()):
        if t.GetClass() == 'PCB_TEXT' and t.GetLayer() == pcbnew.F_Fab:
            fp.Remove(t)
# Part names, for the drawing (the board itself has no silkscreen)
for ref, fp in fps.items():
    if ref.startswith('J') and ref not in ('J1', 'J2', 'J3'):
        bb = fp.GetBoundingBox(False)
        x0, y0, x1, y1 = bx(bb.GetX()), by(bb.GetY()), bx(bb.GetRight()), by(bb.GetBottom())
        v = fp.GetValue()
        if v == 'BTN 2': silk(v, (x0 + x1) / 2, y0 - 0.9, 0.9)          # above it: W1's end is to its left
        elif x1 - x0 > y1 - y0: silk(v, x0 - 0.6 - 0.45 * len(v), (y0 + y1) / 2, 0.9)   # left of a header lying across
        else: silk(v, x1 + 0.9, (y0 + y1) / 2, 0.9, rot=90)
silk('R2 1k, flat', R2_X + 2.0, 26.1, 0.9, rot=90)
silk('W1 wire link', W1_X + 2.0, 31.6, 0.9, rot=90)
silk('USB-A', USB_X + 3.5, BOARD_H - 3.4, 0.9)
silk('ANTENNA: NO COPPER', (KEEPOUT[0] + KEEPOUT[2]) / 2, 4.0, 1.0)
silk('Progestertone main board v2', (KEEPOUT[0] + KEEPOUT[2]) / 2, 8.0, 1.2, pcbnew.B_SilkS)

pcbnew.SaveBoard(OUT, board)

# The design rules live in the project file; SaveBoard writes KiCad's defaults.
import json
pro = OUT.replace('.kicad_pcb', '.kicad_pro')
d = json.load(open(pro))
r = d['board']['design_settings']['rules']
r.update(min_clearance=CLR, min_track_width=W, min_copper_edge_clearance=EDGE_CLEAR, min_hole_clearance=HOLE_CLEAR,
         min_through_hole_diameter=0.8, min_via_diameter=VIA_D, min_via_annular_width=0.4,
         min_hole_to_hole=0.5, min_connection=W)
nc0 = d['net_settings']['classes'][0]
nc0.update(clearance=CLR, track_width=W, via_diameter=VIA_D, via_drill=VIA_DRILL)
sev = d['board']['design_settings']['rule_severities']
# The library footprints are changed on purpose (bigger pads, bottom-only
# copper, standard drills), the jacks and the USB-A stick out past the board
# edge on purpose, the pours keep their floating islands on purpose (see
# zone()), and the DAC board's outline and labels lie over the MIDI jack under
# it on purpose (it stands on a socket; the board has no silkscreen anyway).
for k in ('silk_edge_clearance', 'lib_footprint_mismatch', 'lib_footprint_issues', 'isolated_copper', 'silk_overlap'):
    sev[k] = 'ignore'
json.dump(d, open(pro, 'w'), indent=2)
print('failed:', failed)
