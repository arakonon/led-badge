#!/bin/zsh
# Host-Tests: Encoder-Rundreise und Animationsspeicher mit simuliertem Flash.
# Aufruf: ~/led-badge/tools/hosttest/run_store_sim.sh [Ausgabeordner]
set -e
R=~/led-badge
F=$R/firmware/src
O=${1:-$(mktemp -d)}
CF=(-O1 -g -Wall -Wno-unused-function -Wno-address-of-packed-member -fsanitize=undefined)
clang $CF -I $F $R/tools/hosttest/anim_roundtrip.c $F/anim.c -o $O/anim_rt
$O/anim_rt $R/anim/*.anim
$R/.venv/bin/python $R/tools/hosttest/mk_legacy.py $O >/dev/null
$R/.venv/bin/python $R/tools/anim_upload.py $R/anim/badapple_stretch.anim $R/anim/badapple_stretch.anim:3 \
  --bundle-out $O/two.bndl >/dev/null
$R/.venv/bin/python $R/tools/anim_upload.py $R/anim/test_ball.anim --target charge --bundle-out $O/sprite.bndl >/dev/null
clang $CF -I $R/tools/hosttest/stub -I $F -D'STORE_PTR(a)=((const uint8_t *)sim_flash + ((a) - 0x30000))' \
  $R/tools/hosttest/store_sim.c $F/store.c $F/legacyconv.c $F/anim.c $F/animation.c $F/bmlist.c \
  $F/data.c $F/xbm.c -o $O/store_sim
$O/store_sim --legacy $R/tools/eeprom_185327.bin --preview $O/mix.prev --legacy $O/legacy_mix.bin \
  --legacy $O/legacy_laser.bin --legacy $O/legacy_huge.bin --upload $O/two.bndl --sprite $O/two.bndl $O/sprite.bndl
