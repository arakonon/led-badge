#!/bin/zsh
# Firmware für die Platine B1144C bauen (2 Tasten, T-Pin auf PB6, KEY1 active-low, Tasten hoch/runter getauscht).
#   tools/build_firmware.sh                   -> firmware/build/b1144c/badgemagic-ch582.bin
#   tools/build_firmware.sh --release         -> wie oben, danach nach release/ kopieren (Prüfsumme in release/README.md).
#                                                Nur mit einem am Badge getesteten Stand machen
#   tools/build_firmware.sh -DFLASHTEST=1     -> firmware/build/b1144c-flashtest/ (Testmenü, überschreibt den
#                                                Animationsspeicher!). Ebenso -DPINSCAN=1, -DDRVTEST=1
# Hinweis: Nach Änderungen an Link.ld linkt make nicht neu, dann vorher die .elf im Build-Ordner löschen.
set -e
R=${0:A:h:h}
GCC=($R/toolchain/xpack-riscv-none-elf-gcc-*/bin(N))
(( $#GCC )) && PATH=$GCC[1]:$PATH
command -v riscv-none-elf-gcc >/dev/null || { echo "riscv-none-elf-gcc fehlt: tools/setup_toolchain.sh ausfuehren"; exit 1; }
RELEASE=0
if [[ $1 == --release ]]; then
  RELEASE=1; shift
  (( $# )) && { echo "--release nur für den Standard-Build ohne -D-Optionen"; exit 1; }
fi
DIR=build/b1144c
for d in "$@"; do DIR+=-${${${d#-D}%%=*}:l}; done
cd $R/firmware
# Version fest statt per git describe (firmware/.git gibt es nur im lokalen upstream-Klon): Basis upstream b2137f0
make -j8 PREFIX=riscv-none-elf- KEY_COUNT=2 BUILD_DIR=$DIR VERSION=v0.1-64-gb2137f0-dirty VERSION_ABBR=v0.1 \
  CPU="-march=rv32imac_zicsr_zifencei -mabi=ilp32 -msmall-data-limit=8 -DLED_PIN_T_B6=1 -DKEY1_ACTIVE_LOW=1 -DKEY_SWAP_UPDOWN=1 $*" \
  OPT="-Os -std=gnu17 -Wno-error=incompatible-pointer-types -Wno-error=int-conversion"
echo "Fertig: firmware/$DIR/badgemagic-ch582.bin"
if (( RELEASE )); then
  cp $DIR/badgemagic-ch582.bin $R/release/badgemagic-b1144c.bin
  sum=$(shasum -a 256 $R/release/badgemagic-b1144c.bin | cut -d' ' -f1)
  sed -i.bak "s/^| SHA-256 | .* |$/| SHA-256 | \`$sum\` |/" $R/release/README.md && rm $R/release/README.md.bak
  echo "release/badgemagic-b1144c.bin aktualisiert (SHA-256 $sum). Stand in release/README.md prüfen"
fi
