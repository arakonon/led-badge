# Gemeinsame Hilfen für die Shell-Skripte (macOS und Linux), wird per "source" eingebunden.
# Läuft auch mit dem alten bash 3.2 von macOS.

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
OS=$(uname -s)  # Darwin oder Linux

# wchisp suchen: toolchain/ (tools/setup_toolchain.sh) oder im PATH
find_wchisp() {
  if [ -x "$ROOT/toolchain/wchisp/wchisp" ]; then
    WCHISP=$ROOT/toolchain/wchisp/wchisp
  elif command -v wchisp >/dev/null; then
    WCHISP=$(command -v wchisp)
  else
    echo "wchisp fehlt: tools/setup_toolchain.sh --flash-only ausführen"
    exit 1
  fi
}

# Angesteckte USB-Geräte als eine Zeile. macOS: Vendor/Product-IDs dezimal (aus ioreg),
# Linux: vid:pid hexadezimal (aus /sys)
usb_list() {
  if [ "$OS" = Darwin ]; then
    ioreg -p IOUSB -l -w0 | grep -E '"idVendor"|"idProduct"' | awk '{print $NF}' | paste -sd' ' -
  else
    for d in "${USB_SYSFS:-/sys/bus/usb/devices}"/*; do
      [ -f "$d/idVendor" ] && printf '%s:%s\n' "$(cat "$d/idVendor")" "$(cat "$d/idProduct")"
    done | sort -u | paste -sd' ' -
  fi
}

# Ist in der Liste von usb_list der WCH-ISP-Bootloader (4348:55e0 bzw. 1a86:55e0) dabei?
bootloader_in() {
  case " $1 " in
    *" 4348:55e0 "* | *" 1a86:55e0 "*) return 0 ;;
  esac
  [ "$OS" = Darwin ] && case " $1 " in *" 21984 "*) return 0 ;; esac
  return 1
}

# Linux: Gerätedatei des Bootloaders, z. B. /dev/bus/usb/001/070 (leer, wenn keiner da ist)
bootloader_node() {
  for d in "${USB_SYSFS:-/sys/bus/usb/devices}"/*; do
    [ -f "$d/idVendor" ] || continue
    case "$(cat "$d/idVendor"):$(cat "$d/idProduct")" in
      4348:55e0 | 1a86:55e0)
        printf '%s/%03d/%03d\n' "${USB_DEVFS:-/dev/bus/usb}" "$(cat "$d/busnum")" "$(cat "$d/devnum")"
        return 0 ;;
    esac
  done
}

# Warten, bis wchisp auf den Bootloader zugreifen kann (vorher find_wchisp aufrufen).
# Unter Linux ohne "wchisp probe": Danach endet dort jeder weitere wchisp-Aufruf mit "Operation timed out"
# (github.com/ch32-rs/wchisp/issues/22). Vermutlich, weil probe eine ungerade Zahl von USB-Paketen schickt und
# der Bootloader das Data-Toggle zwischen zwei Aufrufen nicht zurücksetzt. "config reset" schickt eine gerade Zahl.
wait_bootloader_ready() {
  if [ "$OS" = Linux ]; then
    for j in {1..30}; do
      n=$(bootloader_node)
      if [ -n "$n" ] && [ -w "$n" ]; then return 0; fi
      sleep 0.1
    done
    return 1
  fi
  for j in {1..15}; do "$WCHISP" -u probe 2>&1 | grep -q 'Found 1' && break; sleep 0.2; done
  return 0
}

# Hinweis, wenn wchisp den Bootloader sieht, aber nicht darauf zugreifen darf
linux_usb_hint() {
  [ "$OS" = Linux ] || return 0
  echo "Unter Linux fehlen evtl. die USB-Rechte: udev-Regel aus tools/linux/ installieren"
  echo "(Befehl zeigt tools/setup_toolchain.sh an)"
}

sha256() {
  if command -v sha256sum >/dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1
}
