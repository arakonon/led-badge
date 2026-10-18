#!/usr/bin/env bash
# EEPROM (DataFlash, 32 KB) des Badges nur lesen (macOS und Linux). Wartet bis zu 5 min auf den
# WCH-ISP-Bootloader (am Badge KEY2 ca. 3 s halten).   tools/dump_eeprom.sh [ausgabe.bin]
. "$(dirname "$0")/lib.sh"
find_wchisp
W=$WCHISP
OUT=${1:-eeprom_$(date +%H%M%S).bin}
for i in {1..1500}; do
  if bootloader_in "$(usb_list)"; then
    echo "ISP-Bootloader erkannt"
    for j in {1..15}; do "$W" -u probe 2>&1 | grep -q 'Found 1' && break; sleep 0.2; done
    "$W" -u eeprom dump "$OUT" && { echo "GESPEICHERT: $OUT"; exit 0; }
    linux_usb_hint; exit 2
  fi
  sleep 0.2
done
echo "Timeout"; exit 1
