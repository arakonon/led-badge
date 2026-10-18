#!/usr/bin/env bash
# Lädt die Werkzeuge zum Bauen und Flashen der Firmware nach toolchain/ (macOS und Linux, x64 und arm64):
#   - xPack RISC-V GCC 15.2.0-1 (ca. 1,5 GB entpackt), entfällt mit --flash-only
#   - wchisp 0.3.0 (Flash-Tool für den WCH-Bootloader)
# Unter Linux zeigt es zusätzlich den Befehl für die udev-Regel (USB-Rechte zum Flashen).
set -e
. "$(dirname "$0")/lib.sh"
T=$ROOT/toolchain
mkdir -p "$T"
case "$OS-$(uname -m)" in
  Darwin-arm64)                XA=darwin-arm64; WA=macos-arm64 ;;
  Darwin-x86_64)               XA=darwin-x64;   WA=macos-x64 ;;
  Linux-x86_64)                XA=linux-x64;    WA=linux-x64 ;;
  Linux-aarch64 | Linux-arm64) XA=linux-arm64;  WA=linux-aarch64 ;;
  *) echo "Nicht unterstützt: $OS $(uname -m) (es gibt Builds für macOS und Linux, jeweils x64 und arm64)"; exit 1 ;;
esac

if [ "$1" != --flash-only ] && [ ! -d "$T/xpack-riscv-none-elf-gcc-15.2.0-1" ]; then
  echo "Lade xPack RISC-V GCC ($XA) ..."
  curl -fL "https://github.com/xpack-dev-tools/riscv-none-elf-gcc-xpack/releases/download/v15.2.0-1/xpack-riscv-none-elf-gcc-15.2.0-1-$XA.tar.gz" \
    | tar xz -C "$T"
fi
if [ ! -x "$T/wchisp/wchisp" ]; then
  echo "Lade wchisp ($WA) ..."
  mkdir -p "$T/wchisp"
  curl -fL "https://github.com/ch32-rs/wchisp/releases/download/v0.3.0/wchisp-v0.3.0-$WA.tar.gz" \
    | tar xz -C "$T/wchisp" --strip-components 1
  if [ "$OS" = Darwin ]; then xattr -dr com.apple.quarantine "$T" 2>/dev/null || true; fi
fi
if [ "$1" != --flash-only ]; then "$T/xpack-riscv-none-elf-gcc-15.2.0-1/bin/riscv-none-elf-gcc" --version | head -1; fi
"$T/wchisp/wchisp" --version
echo "Toolchain bereit."

if [ "$OS" = Linux ] && [ ! -f /etc/udev/rules.d/99-led-badge.rules ]; then
  echo
  echo "Damit wchisp ohne sudo auf den Bootloader zugreifen darf, einmalig die udev-Regel installieren:"
  echo "  sudo cp $ROOT/tools/linux/99-led-badge.rules /etc/udev/rules.d/ && sudo udevadm control --reload-rules && sudo udevadm trigger"
fi
