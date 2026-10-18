#!/bin/sh
# Python-Umgebung einrichten (.venv mit bleak, pillow, hidapi) und prüfen, ob ffmpeg da ist. macOS und Linux.
set -e
cd "$(dirname "$0")"
if command -v uv >/dev/null; then
  uv venv .venv && uv pip install --python .venv/bin/python -r requirements.txt
else
  python3 -m venv .venv || { echo "venv fehlt (Debian/Ubuntu: sudo apt install python3-venv)"; exit 1; }
  .venv/bin/pip install -r requirements.txt
fi
if ! command -v ffmpeg >/dev/null; then
  if [ "$(uname -s)" = Darwin ]; then
    echo "Hinweis: ffmpeg fehlt (für Videos/GIFs nötig): brew install ffmpeg"
  else
    echo "Hinweis: ffmpeg fehlt (für Videos/GIFs nötig), z. B.: sudo apt install ffmpeg"
  fi
fi
if [ "$(uname -s)" = Linux ] && ! command -v bluetoothctl >/dev/null; then
  echo "Hinweis: Bluetooth läuft unter Linux über BlueZ (z. B.: sudo apt install bluez)"
fi
echo "Fertig. Start: ./studio"
