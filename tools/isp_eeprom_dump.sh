#!/bin/zsh
# Wartet bis zu 5 min auf den WCH-ISP-Bootloader, dann EEPROM (DataFlash) nur lesen.
W=~/led-badge/tools/wchisp-macos-arm64/wchisp
OUT=${1:-~/led-badge/tools/eeprom_$(date +%H%M%S).bin}
for i in {1..1500}; do
  if ioreg -p IOUSB -l -w0 | grep -q '"idProduct" = 21984'; then
    echo "ISP-Bootloader erkannt"
    for j in {1..15}; do $W -u probe 2>&1 | grep -q 'Found 1' && break; sleep 0.2; done
    $W -u eeprom dump "$OUT" && echo "GESPEICHERT: $OUT"; exit $?
  fi
  sleep 0.2
done
echo "Timeout"; exit 1
