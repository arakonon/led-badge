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

# Hinweis, wenn wchisp den Bootloader sieht, aber nicht darauf zugreifen darf
linux_usb_hint() {
  [ "$OS" = Linux ] || return 0
  echo "Unter Linux fehlen evtl. die USB-Rechte: udev-Regel aus tools/linux/ installieren"
  echo "(Befehl zeigt tools/setup_toolchain.sh an)"
}

sha256() {
  if command -v sha256sum >/dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1
}
