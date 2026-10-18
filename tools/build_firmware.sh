#!/usr/bin/env bash
# Firmware für die Platine B1144C bauen (2 Tasten, T-Pin auf PB6, KEY1 active-low, Tasten hoch/runter getauscht).
#   tools/build_firmware.sh                   -> firmware/build/b1144c/badgemagic-ch582.bin
#   tools/build_firmware.sh --release         -> wie oben, danach nach release/ kopieren (Prüfsumme in release/README.md).
#                                                Nur mit einem am Badge getesteten Stand machen
#   tools/build_firmware.sh -DFLASHTEST=1     -> firmware/build/b1144c-flashtest/ (Testmenü, überschreibt den
#                                                Animationsspeicher!). Ebenso -DPINSCAN=1, -DDRVTEST=1
# Hinweis: Nach Änderungen an Link.ld linkt make nicht neu, dann vorher die .elf im Build-Ordner löschen.
set -e
. "$(dirname "$0")/lib.sh"
for d in "$ROOT"/toolchain/xpack-riscv-none-elf-gcc-*/bin; do
  if [ -d "$d" ]; then PATH=$d:$PATH; fi
done
if ! command -v riscv-none-elf-gcc >/dev/null; then
  echo "riscv-none-elf-gcc fehlt: tools/setup_toolchain.sh ausführen"; exit 1
fi
RELEASE=0
if [ "$1" = --release ]; then
  RELEASE=1; shift
  if [ $# -gt 0 ]; then echo "--release nur für den Standard-Build ohne -D-Optionen"; exit 1; fi
fi
DIR=build/b1144c
for d in "$@"; do
  x=${d#-D}; x=${x%%=*}
  DIR=$DIR-$(echo "$x" | tr '[:upper:]' '[:lower:]')
done
cd "$ROOT/firmware"
JOBS=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)
# Version fest statt per git describe (firmware/.git gibt es nur im lokalen upstream-Klon): Basis upstream b2137f0
make -j"$JOBS" PREFIX=riscv-none-elf- KEY_COUNT=2 BUILD_DIR=$DIR VERSION=v0.1-64-gb2137f0-dirty VERSION_ABBR=v0.1 \
  CPU="-march=rv32imac_zicsr_zifencei -mabi=ilp32 -msmall-data-limit=8 -DLED_PIN_T_B6=1 -DKEY1_ACTIVE_LOW=1 -DKEY_SWAP_UPDOWN=1 $*" \
  OPT="-Os -std=gnu17 -Wno-error=incompatible-pointer-types -Wno-error=int-conversion"
echo "Fertig: firmware/$DIR/badgemagic-ch582.bin"
if [ $RELEASE = 1 ]; then
  cp "$DIR/badgemagic-ch582.bin" "$ROOT/release/badgemagic-b1144c.bin"
  sum=$(sha256 "$ROOT/release/badgemagic-b1144c.bin")
  sed -i.bak "s/^| SHA-256 | .* |$/| SHA-256 | \`$sum\` |/" "$ROOT/release/README.md" && rm "$ROOT/release/README.md.bak"
  echo "release/badgemagic-b1144c.bin aktualisiert (SHA-256 $sum). Stand in release/README.md prüfen"
fi
