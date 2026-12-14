#!/bin/sh
# Regenerates the main board from generator/design.py, checks it, and writes
# the milling files. Needs KiCad 10 (kicad-cli and its pcbnew Python module),
# numpy, and Inkscape for the pictures.
set -e
cd "$(dirname "$0")/generator"
python3 make_pcb.py
python3 fill.py ../kicad/main_board.kicad_pcb    # separate process: filling a fresh board in-process is unreliable
python3 make_sch.py
cd ../kicad
kicad-cli sch erc --severity-all --exit-code-violations -o ../erc.txt main_board.kicad_sch
kicad-cli pcb drc --severity-all --schematic-parity --exit-code-violations -o ../drc.txt main_board.kicad_pcb
rm -rf ../gerber && mkdir -p ../gerber
kicad-cli pcb export gerbers --layers F.Cu,B.Cu,Edge.Cuts -o ../gerber/ main_board.kicad_pcb
kicad-cli pcb export drill --format excellon --excellon-units mm --generate-map --map-format pdf -o ../gerber/ main_board.kicad_pcb
kicad-cli sch export pdf -o ../main_board_schematic.pdf main_board.kicad_sch
kicad-cli sch export bom --fields 'Reference,Value,Footprint,${QUANTITY}' --group-by Value,Footprint \
    --exclude-dnp -o ../main_board_BOM.csv main_board.kicad_sch
# Pictures for the README, both seen from the top: the top copper with the labels and part outlines, and the bottom copper with the labels
T=$(mktemp -d)
kicad-cli pcb export svg --layers F.Cu,F.Fab,F.SilkS,Edge.Cuts --mode-single --fit-page-to-board --exclude-drawing-sheet -o "$T/top.svg" main_board.kicad_pcb
kicad-cli pcb export svg --layers B.Cu,F.SilkS,Edge.Cuts --mode-single --fit-page-to-board --exclude-drawing-sheet -o "$T/bottom.svg" main_board.kicad_pcb
for s in top bottom; do
    inkscape "$T/$s.svg" --export-type=png --export-width=800 --export-background=white --export-filename="../pcb_$s.png" >/dev/null 2>&1
done
rm -rf "$T"
echo "ERC and DRC clean; milling files in hardware/main_board/gerber/"
