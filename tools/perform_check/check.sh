#!/bin/sh
# Checks the perform layer (arpeggiator, chords, scale, pedal, instruments, kit, presets) on
# a PC: its MIDI logic against a stand-in for the chips that records what it
# is sent, then the whole chain with the real chips (nothing set gives the
# same samples as the chips alone; instruments put the engines back).
#   check.sh                      run the checks
#   check.sh demo tune.wav [tune.mid]
#                                 write a tune using it all, and its MIDI
#   check.sh kit-demo tune.wav [tune.mid]
#                                 the same for the kit's drums and sound effects
#   check.sh play song.mid song.wav
#                                 play a MIDI file through the whole chain
set -e
here=$(cd "$(dirname "$0")" && pwd)
main="$here/../../firmware/main"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

flags="-O2 -std=c++20 -Wall -Wextra -I$main"
g++ $flags -I"$here" "$here/chain.cpp" "$main/perform.cpp" "$main/chips.cpp" "$main/gb_synth.cpp" \
    "$main/nes_synth.cpp" -o "$work/chain"

case "$1" in
    demo|kit-demo) "$work/chain" "$1" "$2" $3; exit ;;
    play) "$work/chain" play "$2" "$3"; exit ;;
esac

g++ $flags -I"$here" "$here/logic.cpp" "$here/spy_chips.cpp" "$main/perform.cpp" -o "$work/logic"
fails=0
"$work/logic" || fails=1
"$work/chain" || fails=1
exit $fails
