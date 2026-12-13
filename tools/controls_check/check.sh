#!/bin/sh
# Checks the keyboard controls (controls.c) on a PC: pass-through, knob
# learn, the settings each key picks, maps per keyboard and the blob kept
# in flash.
set -e
here=$(cd "$(dirname "$0")" && pwd)
main="$here/../../firmware/main"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

gcc -O2 -std=c11 -Wall -Wextra -I"$main" "$here/check.c" "$main/controls.c" -o "$work/check"
"$work/check"
