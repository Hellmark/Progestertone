#!/bin/sh
# Exports the panel hub for a board house (JLCPCB or PCBWay): Gerbers with
# mask and silkscreen, drill files, and each house's BOM and placement file,
# from the KiCad board itself. Only exports: it never changes the board.
# Needs KiCad 10.
set -e
cd "$(dirname "$0")"
FAB=$(pwd)
PCB=../kicad/panel_hub.kicad_pcb
T=$(mktemp -d)
kicad-cli pcb drc --severity-error --exit-code-violations -o "$T/drc.txt" "$PCB" >/dev/null || {
    cat "$T/drc.txt"; rm -rf "$T"; exit 1; }
rm -rf gerber && mkdir gerber
kicad-cli pcb export gerbers --layers F.Cu,B.Cu,F.Mask,B.Mask,F.SilkS,B.SilkS,Edge.Cuts \
    --subtract-soldermask -o gerber/ "$PCB" >/dev/null
kicad-cli pcb export drill --format excellon --excellon-units mm --excellon-separate-th \
    -o gerber/ "$PCB" >/dev/null
rm -f panel_hub_gerbers.zip
(cd gerber && zip -q "$FAB/panel_hub_gerbers.zip" *)
# KiCad's Python prints memory-leak notices on exit; keep only real output.
out=$(python3 ../../make_fab.py "$PCB" . 2>&1) || { echo "$out" | grep -v '^swig/python'; rm -rf "$T"; exit 1; }
echo "$out" | grep -v '^swig/python' || true
rm -rf "$T"
echo "Board house files in hardware/panel_hub/fab/"
