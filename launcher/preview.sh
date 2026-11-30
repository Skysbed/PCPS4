#!/bin/bash
# Draws every screen on a computer, without a console: preview.sh <library root> <output folder> [film|time]
# Generate launcher_font.h and launcher_sounds.h first (see README.md). HOSTCC picks the compiler.
set -e; cd "$(dirname "$0")"; mkdir -p "$2"
${HOSTCC:-cc} ${OPT:--O2} -Wall -Wno-unused-function -DPCPS4_ROOT="\"$1\"" -DPCPS4_CMDLINE="\"$1/cmdline.txt\"" -DPCPS4_ENV="\"$1/env.txt\"" preview.c -o "$2/.bin" -lpthread
"$2/.bin" "$2" $3
