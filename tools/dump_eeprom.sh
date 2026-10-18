#!/bin/zsh
# EEPROM (DataFlash, 32 KB) des Badges nur lesen. Wartet bis zu 5 min auf den WCH-ISP-Bootloader
# (am Badge KEY2 ca. 3 s halten).   tools/dump_eeprom.sh [ausgabe.bin]
R=${0:A:h:h}
W=$R/toolchain/wchisp/wchisp
[[ -x $W ]] || W=$(command -v wchisp) || { echo "wchisp fehlt: tools/setup_toolchain.sh ausfuehren"; exit 1; }
OUT=${1:-eeprom_$(date +%H%M%S).bin}
for i in {1..1500}; do
  if ioreg -p IOUSB -l -w0 | grep -q '"idProduct" = 21984'; then
    echo "ISP-Bootloader erkannt"
    for j in {1..15}; do $W -u probe 2>&1 | grep -q 'Found 1' && break; sleep 0.2; done
    $W -u eeprom dump "$OUT" && echo "GESPEICHERT: $OUT"; exit $?
  fi
  sleep 0.2
done
echo "Timeout"; exit 1
