#!/bin/sh
# Renders the app's screens on a PC: tools/preview.sh [output folder]
set -e
cd "$(dirname "$0")/.."
out=${1:-build-preview}
mkdir -p "$out"
cc -std=gnu11 -O1 -g -Wall -fsanitize=address,undefined -Itools/host -Isource -I../common -isystem third_party \
    tools/preview.c source/ui.c source/draw.c -lm -o "$out/preview"
"$out/preview" "$out"
