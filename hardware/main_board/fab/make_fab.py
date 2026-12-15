#!/usr/bin/env python3
"""Writes the JLCPCB and PCBWay assembly files (BOM and placement) for the
board-house copy of the main board, from the board itself and parts.csv.
Runs with KiCad's Python (it needs pcbnew). Usage: make_fab.py <board> <out>"""
import csv
import os
import sys

import pcbnew

HERE = os.path.dirname(os.path.abspath(__file__))


def read_parts():
    with open(os.path.join(HERE, 'parts.csv'), newline='') as f:
        return {row['Designator']: row for row in csv.DictReader(f)}


def pad_centre(pads):
    """The middle of the pads' spread, in board mm with Y up as in the
    Gerbers. The board houses place a part by the middle of its footprint;
    KiCad's own anchor is often pin 1."""
    xs = [pcbnew.ToMM(p.GetPosition().x) for p in pads]
    ys = [-pcbnew.ToMM(p.GetPosition().y) for p in pads]
    return (min(xs) + max(xs)) / 2, (min(ys) + max(ys)) / 2


def split_rows(pads, n):
    """A footprint that takes n separate parts (the dev board's socket rows):
    its pads grouped into n rows, left to right or top to bottom."""
    for axis in (lambda p: p.GetPosition().x, lambda p: p.GetPosition().y):
        keys = sorted({axis(p) for p in pads})
        if len(keys) == n:
            return [[p for p in pads if axis(p) == k] for k in keys]
    raise SystemExit(f'Cannot split {pads[0].GetParentFootprint().GetReference()} into {n} rows')


def placements(board, parts):
    """(designator, part row, x, y, KiCad rotation) for each part placed."""
    out = []
    for fp in sorted(board.GetFootprints(), key=lambda f: f.GetReference()):
        if fp.IsExcludedFromPosFiles():
            continue
        ref = fp.GetReference()
        if ref not in parts:
            raise SystemExit(f'On the board but not in parts.csv: {ref}')
        row = parts[ref]
        n = int(row['Qty per designator'])
        pads = list(fp.Pads())
        groups = [pads] if n == 1 else split_rows(pads, n)
        for i, g in enumerate(groups):
            name = ref if n == 1 else ref + 'ABCDEFGH'[i]
            out.append((name, row) + pad_centre(g) + (fp.GetOrientationDegrees(),))
    missing = set(parts) - {p[1]['Designator'] for p in out}
    if missing:
        raise SystemExit('In parts.csv but not on the board: ' + ', '.join(sorted(missing)))
    return out


def main():
    board = pcbnew.LoadBoard(sys.argv[1])
    out = sys.argv[2]
    parts = read_parts()
    placed = placements(board, parts)

    # BOM lines group designators that share a part.
    groups = {}
    for name, row, *_ in placed:
        fp = board.FindFootprintByReference(row['Designator'])
        key = (row['Part'], row['LCSC Part #'], row['Manufacturer'], row['Mfg Part #'],
               fp.GetFPID().GetLibItemName().wx_str(), row['Notes'])
        groups.setdefault(key, []).append(name)

    with open(os.path.join(out, 'jlcpcb_BOM.csv'), 'w', newline='') as f:
        w = csv.writer(f)
        w.writerow(['Comment', 'Designator', 'Footprint', 'LCSC Part #'])
        for (part, lcsc, _, _, pkg, _), names in groups.items():
            w.writerow([part, ','.join(names), pkg, lcsc])

    with open(os.path.join(out, 'pcbway_BOM.csv'), 'w', newline='') as f:
        w = csv.writer(f)
        w.writerow(['Item #', 'Designator', 'Qty', 'Manufacturer', 'Mfg Part #',
                    'Description / Value', 'Package/Footprint', 'Type', 'Your Instructions / Notes'])
        for i, ((part, _, maker, mpn, pkg, notes), names) in enumerate(groups.items(), 1):
            w.writerow([i, ','.join(names), len(names), maker, mpn, part, pkg, 'THT', notes])

    # Placement, in the Gerbers' coordinates. JLCPCB's rotations are against
    # its own footprints, which often lie 90 or 180 degrees round from KiCad's,
    # so parts.csv gives each part's turn; PCBWay gets KiCad's rotations.
    for name, jlc in (('jlcpcb_CPL.csv', True), ('pcbway_centroid.csv', False)):
        with open(os.path.join(out, name), 'w', newline='') as f:
            w = csv.writer(f)
            w.writerow(['Designator', 'Mid X', 'Mid Y', 'Layer', 'Rotation'])
            for ref, row, x, y, rot in placed:
                if jlc:
                    rot += float(row['JLC rotation'])
                w.writerow([ref, f'{x:.3f}mm', f'{y:.3f}mm', 'Top', f'{rot % 360:g}'])


if __name__ == '__main__':
    main()
