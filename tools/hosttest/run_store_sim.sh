#!/usr/bin/env bash
# Host-Tests: Encoder-Rundreise und Animationsspeicher mit simuliertem Flash (meldet u. a. doppelt
# beschriebene Flash-Wörter). Braucht clang (macOS: Xcode Command Line Tools) oder gcc (CC=gcc) und die
# Python-Umgebung (setup.sh).
# Aufruf: tools/hosttest/run_store_sim.sh [Ausgabeordner]
set -e
. "$(dirname "$0")/../lib.sh"
R=$ROOT
F=$R/firmware/src
T=$R/tools/hosttest
O=${1:-$(mktemp -d)}
CC=${CC:-clang}
CF="-O1 -g -Wall -Wno-unused-function -Wno-address-of-packed-member -fsanitize=undefined"
$CC $CF -I "$F" "$T/anim_roundtrip.c" "$F/anim.c" -o "$O/anim_rt"
"$O/anim_rt" "$R"/examples/anim/*.anim
"$R/.venv/bin/python" "$T/mk_legacy.py" "$O" >/dev/null
"$R/.venv/bin/python" "$R/tools/anim_upload.py" "$R/examples/anim/badapple_stretch.anim" "$R/examples/anim/badapple_stretch.anim:3" \
  "$R/examples/anim/test_ball.anim" --bundle-out "$O/two.bndl" >/dev/null
"$R/.venv/bin/python" "$R/tools/anim_upload.py" "$R/examples/anim/test_ball.anim" --target charge --bundle-out "$O/sprite.bndl" >/dev/null
$CC $CF -I "$T/stub" -I "$F" -D'STORE_PTR(a)=((const uint8_t *)sim_flash + ((a) - 0x30000))' \
  "$T/store_sim.c" "$F/store.c" "$F/legacyconv.c" "$F/anim.c" "$F/animation.c" "$F/bmlist.c" \
  "$F/data.c" "$F/xbm.c" -o "$O/store_sim"
"$O/store_sim" --legacy "$T/fixtures/eeprom_sample.bin" --preview "$O/mix.prev" --legacy "$O/legacy_mix.bin" \
  --legacy "$O/legacy_laser.bin" --legacy "$O/legacy_huge.bin" --upload "$O/two.bndl" --sprite "$O/two.bndl" "$O/sprite.bndl"
