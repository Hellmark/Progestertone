#!/bin/sh
# Renders The_SynthNES's simulator's two test sequences through both copies of
# the sound engine (The_SynthNES's Pico sketch and firmware/main/nes_synth.cpp
# here) and checks that the samples are identical. Run it after changing either
# copy. Looks for The_SynthNES next to this project; set SYNTHNES to its folder
# if it is somewhere else.
set -e
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
fw="$repo/firmware"
synthnes=${SYNTHNES:-$repo/../The_SynthNES}
sim="$synthnes/tools/host_sim"
if [ ! -f "$sim/main.cpp" ]; then
    echo "The_SynthNES's simulator isn't at $sim: set SYNTHNES to The_SynthNES's folder" >&2
    exit 2
fi
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

gcc -O2 -c -I"$fw/components/midi_core/include" "$fw/components/midi_core/midi_parser.c" -o "$work/midi_parser.o"
g++ -O2 -std=c++20 -I"$fw/main" -I"$fw/components/midi_core/include" \
    "$here/harness.cpp" "$fw/main/nes_synth.cpp" "$work/midi_parser.o" -o "$work/harness"
(cd "$sim" && g++ -O2 -std=c++20 -I. main.cpp ../../firmware/The_SynthNES/bt_audio.cpp -o "$work/sim")

fails=0
for mode in default volume; do
    arg=; [ "$mode" = volume ] && arg=volume
    (cd "$work" && ./sim $arg > /dev/null && tail -c +45 out.wav > "pico_$mode.raw")
    "$work/harness" $arg > "$work/esp_$mode.raw"
    if cmp -s "$work/pico_$mode.raw" "$work/esp_$mode.raw"; then
        echo "ok   $mode: identical"
    else
        echo "FAIL $mode: the two engines differ"; fails=1
    fi
done
exit $fails
