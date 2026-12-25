#!/usr/bin/env sh
# Host tests: the real firmware sources, compiled for the PC with the FT900
# and the RTOS mocked. Needs a C99 compiler (cc / gcc / clang).
set -eu
cd "$(dirname "$0")/../.."
CC=${CC:-cc}
OUT=${TMPDIR:-/tmp}/sova_digiframe_tests
mkdir -p "$OUT"
FLAGS="-std=c99 -Wall -Wextra -Werror -DDF64_TEST -DSOVA_HOST_TEST -Itests/host/include -Ifirmware/include"

chain() {   # $1 = name, rest = extra -D flags
    name=$1; shift
    $CC $FLAGS "$@" firmware/src/digiframe64.c firmware/src/utf8_text.c tests/host/test_chain.c -o "$OUT/$name"
    "$OUT/$name"
}

# Default mounting: P2/P1 on top (both turned 180 degrees), P4/P3 below.
chain chain_default

# The old placement can be restored from config alone, all panels upright.
chain chain_original \
   -DDF64_TOP_LEFT_PANEL=4 -DDF64_TOP_RIGHT_PANEL=3 \
   -DDF64_BOTTOM_LEFT_PANEL=2 -DDF64_BOTTOM_RIGHT_PANEL=1 \
   -DDF64_P1_ROTATION=0 -DDF64_P2_ROTATION=0 \
   -DDF64_P3_ROTATION=0 -DDF64_P4_ROTATION=0

# Per-panel 90/270 degree turns.
chain chain_quarter_turns -DDF64_P1_ROTATION=90 -DDF64_P2_ROTATION=270

# A different HUB75 cable order, without touching rendering or mounting.
chain chain_rewired \
   -DDF64_P3_FT900_SLOT=1 -DDF64_P4_FT900_SLOT=2 \
   -DDF64_P2_FT900_SLOT=3 -DDF64_P1_FT900_SLOT=4

# Clock, JSON and the SoVa app protocol.
$CC $FLAGS firmware/src/clock.c firmware/src/json_lite.c firmware/src/remote_control.c \
   firmware/src/digiframe64.c firmware/src/utf8_text.c tests/host/mock_ft900.c tests/host/test_net.c \
   -o "$OUT/net"
"$OUT/net"

# Telegram command parser (no network).
$CC $FLAGS -DTELEGRAM_CONTROL_TEST firmware/src/telegram_control.c \
   firmware/src/digiframe64.c firmware/src/utf8_text.c tests/host/mock_ft900.c tests/host/test_telegram.c \
   -o "$OUT/telegram"
"$OUT/telegram"
