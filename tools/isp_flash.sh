#!/bin/zsh
# Wartet bis zu 5 min (Echtzeit) auf den WCH-ISP-Bootloader (PID 0x55e0), dann config reset + flash.
# wchisp haengt manchmal nach "Device reset" -> nach erfolgreichem Verify wird es beendet.
W=~/led-badge/tools/wchisp-macos-arm64/wchisp
BIN=${1:-~/led-badge/firmware/build/b1144c/badgemagic-ch582.bin}
echo "Firmware: $BIN"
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
