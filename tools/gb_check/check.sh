#!/bin/sh
# Checks the Game Boy engine and the chips layer on a PC: pitch, shapes,
# panning, sweep, noise, envelopes, the channel CCs, and that the NES engine
# comes through the chips layer sample for sample as it does on its own (so
# engine_check's match with The_SynthNES still holds). With a file name, also
# writes a short tune on both chips to it, to listen to; with a second one, the
# tune's MIDI too (check.sh tune.wav tune.mid).
set -e
here=$(cd "$(dirname "$0")" && pwd)
main="$here/../../firmware/main"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

g++ -O2 -std=c++20 -Wall -Wextra -I"$main" "$here/check.cpp" "$main/chips.cpp" "$main/gb_synth.cpp" \
    "$main/nes_synth.cpp" -o "$work/check"

fails=0
"$work/check" || fails=1
for mode in default volume; do
    arg=; [ "$mode" = volume ] && arg=volume
    "$work/check" nes-direct $arg > "$work/direct.raw"
    "$work/check" nes-chips $arg > "$work/chips.raw"
    if cmp -s "$work/direct.raw" "$work/chips.raw"; then
        echo "ok   NES through the chips layer, $mode sequence: identical"
    else
        echo "FAIL NES through the chips layer, $mode sequence: differs"; fails=1
    fi
done
if [ -n "$1" ]; then
    "$work/check" demo "$1" $2
fi
exit $fails
