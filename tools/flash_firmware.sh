#!/bin/zsh
# Firmware per USB flashen (macOS). Wartet bis zu 5 min auf den WCH-ISP-Bootloader (USB 4348:55e0),
# dann wchisp "config reset" + "flash". Bootloader am Badge: KEY2 ca. 3 s halten, bis ein Pixel leuchtet.
#   tools/flash_firmware.sh                     -> eigener Build (firmware/build/b1144c/), sonst die fertige
#                                                  Firmware aus release/
#   tools/flash_firmware.sh pfad/zur/firmware.bin
# wchisp haengt manchmal nach "Device reset" -> nach erfolgreichem Verify wird es beendet.
R=${0:A:h:h}
W=$R/toolchain/wchisp/wchisp
[[ -x $W ]] || W=$(command -v wchisp) || { echo "wchisp fehlt: tools/setup_toolchain.sh ausfuehren"; exit 1; }
BIN=$1
[[ -z $BIN && -f $R/firmware/build/b1144c/badgemagic-ch582.bin ]] && BIN=$R/firmware/build/b1144c/badgemagic-ch582.bin
[[ -z $BIN ]] && BIN=$R/release/badgemagic-b1144c.bin
[[ -f $BIN ]] || { echo "Firmware nicht gefunden: $BIN"; exit 1; }
echo "Firmware: $BIN"
echo "Jetzt am Badge KEY2 ca. 3 s halten, bis ein einzelnes Pixel leuchtet ..."
end=$((SECONDS + 300)); last=""
while (( SECONDS < end )); do
  now=$(ioreg -p IOUSB -l -w0 | grep -E '"idVendor"|"idProduct"' | awk '{print $NF}' | paste -sd' ' -)
  [[ "$now" != "$last" ]] && { echo "$(date +%T) USB: [${now:-nichts}]"; last="$now"; }
  if [[ "$now" == *21984* ]]; then
    echo "ISP-Bootloader erkannt"
    for j in {1..15}; do $W -u probe 2>&1 | grep -q 'Found 1' && break; sleep 0.2; done
    echo "--- config reset"; $W -u config reset || exit 2
    echo "--- flash"
    log=$(mktemp); $W -u flash "$BIN" > "$log" 2>&1 & pid=$!
    for k in {1..300}; do
      kill -0 $pid 2>/dev/null || break
      grep -q 'Device reset\|Error' "$log" && { sleep 1; kill $pid 2>/dev/null; break; }
      sleep 0.2
    done
    cat "$log"; ok=$(grep -c 'Verify OK' "$log"); rm -f "$log"
    (( ok )) && { echo "FERTIG"; exit 0; } || { echo "FEHLER beim Flashen"; exit 3; }
  fi
  sleep 0.2
done
echo "Timeout"; exit 1
