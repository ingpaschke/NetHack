#!/bin/sh
# Exercise the help menu with only the files shipped in the ATW800 ZIP.
set -eu
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
unzip -q "${1:-build-atw/nethack-atw.zip}" -d "$work"
t4=${T800:-/opt/llvm-t800}/bin/t4

for cpu in -s4 -s8; do
    cp -R "$work/NETHACK" "$work/game$cpu"
    cd "$work/game$cpu"
    # Accept a random character and skip the tutorial. Space dismisses
    # each text window. Save and restart to catch broken file handling.
    printf 'Guide\ny n?b ?c ?d ?h ?i ?m ?n ?p Sy  ' |
        timeout 45 "$t4" "$cpu" -sm 22 -sr -se -ss -sb nethack.btl >new.log 2>&1
    if grep -aE 'Cannot open|input exhausted|panic' new.log; then
        exit 1
    fi
    for text in 'Welcome to NetHack!' 'without picking up objects/fighting' \
                'NetHack History file' 'Boolean options not under' \
                'How dynamically setting options works' \
                'terse description of nethack' 'NETHACK GENERAL PUBLIC LICENSE' \
                'for the Atari ATW800/2' 'RESULT 0'; do
        grep -aFq "$text" new.log || { echo "Missing $text ($cpu)" >&2; exit 1; }
    done
    test -s save/Guide.svh
    printf 'Guide\n?b Sy  ' |
        timeout 45 "$t4" "$cpu" -sm 22 -sr -se -ss -sb nethack.btl >restore.log 2>&1
    grep -aFq 'welcome back to NetHack!' restore.log
    grep -aFq 'Have Fun, and Happy Hacking!' restore.log
    grep -aFq 'RESULT 0' restore.log
    echo "$cpu passed all eight help pages, save and restore"
done
