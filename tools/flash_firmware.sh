#!/usr/bin/env bash
# Firmware per USB flashen (macOS und Linux). Wartet bis zu 5 min auf den WCH-ISP-Bootloader (USB 4348:55e0),
# dann wchisp "config reset" + "flash". Bootloader am Badge: KEY2 ca. 3 s halten, bis ein Pixel leuchtet
# (erstes Flashen: C3-Trick, siehe README).
#   tools/flash_firmware.sh                     -> eigener Build (firmware/build/b1144c/), sonst die fertige
#                                                  Firmware aus release/
#   tools/flash_firmware.sh pfad/zur/firmware.bin
# wchisp haengt manchmal nach "Device reset" -> nach erfolgreichem Verify wird es beendet.
. "$(dirname "$0")/lib.sh"
find_wchisp
W=$WCHISP
BIN=$1
[ -z "$BIN" ] && [ -f "$ROOT/firmware/build/b1144c/badgemagic-ch582.bin" ] && BIN=$ROOT/firmware/build/b1144c/badgemagic-ch582.bin
[ -z "$BIN" ] && BIN=$ROOT/release/badgemagic-b1144c.bin
[ -f "$BIN" ] || { echo "Firmware nicht gefunden: $BIN"; exit 1; }
echo "Firmware: $BIN"
echo "Jetzt am Badge KEY2 ca. 3 s halten, bis ein einzelnes Pixel leuchtet ..."
end=$((SECONDS + 300)); last="-"
while [ $SECONDS -lt $end ]; do
  now=$(usb_list)
  [ "$now" != "$last" ] && { echo "$(date +%T) USB: [${now:-nichts}]"; last=$now; }
  if bootloader_in "$now"; then
    echo "ISP-Bootloader erkannt"
    wait_bootloader_ready || { echo "Kein Zugriff auf den Bootloader"; linux_usb_hint; exit 2; }
    echo "--- config reset"; "$W" -u config reset || { linux_usb_hint; exit 2; }
    echo "--- flash"
    log=$(mktemp); "$W" -u flash "$BIN" > "$log" 2>&1 & pid=$!
    for k in {1..300}; do
      kill -0 $pid 2>/dev/null || break
      grep -q 'Device reset\|Error' "$log" && { sleep 1; kill $pid 2>/dev/null; break; }
      sleep 0.2
    done
    cat "$log"; ok=$(grep -c 'Verify OK' "$log"); rm -f "$log"
    [ "$ok" -gt 0 ] && { echo "FERTIG"; exit 0; } || { echo "FEHLER beim Flashen"; exit 3; }
  fi
  sleep 0.2
done
echo "Timeout"; exit 1
