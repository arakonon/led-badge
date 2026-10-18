#!/bin/zsh
# Lädt die Werkzeuge zum Bauen und Flashen der Firmware nach toolchain/ (nur macOS, Apple Silicon oder Intel):
#   - xPack RISC-V GCC 15.2.0-1 (ca. 1,5 GB entpackt), entfällt mit --flash-only
#   - wchisp 0.3.0 (Flash-Tool für den WCH-Bootloader)
set -e
R=${0:A:h:h}
T=$R/toolchain
mkdir -p $T
case $(uname -m) in
  arm64) XA=darwin-arm64; WA=macos-arm64 ;;
  *)     XA=darwin-x64;   WA=macos-x64 ;;
esac

if [[ $1 != --flash-only && ! -d $T/xpack-riscv-none-elf-gcc-15.2.0-1 ]]; then
  echo "Lade xPack RISC-V GCC ..."
  curl -fL https://github.com/xpack-dev-tools/riscv-none-elf-gcc-xpack/releases/download/v15.2.0-1/xpack-riscv-none-elf-gcc-15.2.0-1-$XA.tar.gz \
    | tar xz -C $T
fi
if [[ ! -x $T/wchisp/wchisp ]]; then
  echo "Lade wchisp ..."
  mkdir -p $T/wchisp
  curl -fL https://github.com/ch32-rs/wchisp/releases/download/v0.3.0/wchisp-v0.3.0-$WA.tar.gz \
    | tar xz -C $T/wchisp --strip-components 1
  xattr -dr com.apple.quarantine $T 2>/dev/null || true
fi
[[ $1 == --flash-only ]] || $T/xpack-riscv-none-elf-gcc-15.2.0-1/bin/riscv-none-elf-gcc --version | head -1
$T/wchisp/wchisp --version
echo "Toolchain bereit."
