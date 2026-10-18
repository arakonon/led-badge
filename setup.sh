#!/bin/sh
# Python-Umgebung einrichten (.venv mit bleak, pillow, hidapi) und prüfen, ob ffmpeg da ist.
set -e
cd "$(dirname "$0")"
if command -v uv >/dev/null; then
  uv venv .venv && uv pip install --python .venv/bin/python -r requirements.txt
else
  python3 -m venv .venv && .venv/bin/pip install -r requirements.txt
fi
command -v ffmpeg >/dev/null || echo "Hinweis: ffmpeg fehlt (für Videos/GIFs nötig): brew install ffmpeg"
echo "Fertig. Start: ./studio  (oder Doppelklick auf 'Badge Studio.command')"
