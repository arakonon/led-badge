#!/usr/bin/env python3
"""Beispiel: eigene Animation mit Pillow zeichnen und per Bluetooth in den Animationsspeicher laden.

Am Badge vorher BT-PAIRING wählen, danach ANIMATION.

    .venv/bin/python examples/eigener_code.py              # senden
    .venv/bin/python examples/eigener_code.py --pin 1234   # bei SECURITY am Badge
"""
import argparse
import sys
from pathlib import Path

from PIL import Image, ImageDraw

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from anim_upload import build_bundle, frames_to_anim, upload  # noqa: E402

W, H = 44, 11

p = argparse.ArgumentParser()
p.add_argument("--pin", help="PIN, die der Badge bei SECURITY anzeigt")
a = p.parse_args()

# Ein Ball springt hin und her: 1 Bild = 44×11 Pixel, hell = LED an
frames = []
for i in range(80):
    x = i if i < 40 else 80 - i
    img = Image.new("L", (W, H), 0)
    d = ImageDraw.Draw(img)
    d.rectangle([0, 0, W - 1, H - 1], outline=255)  # Rahmen
    d.ellipse([x + 1, 3, x + 5, 7], fill=255)       # Ball
    frames.append(img)

anim = frames_to_anim(frames, frame_us=40_000)   # 40 ms je Bild = 25 Bilder/s
bundle = build_bundle([(anim, 3)])               # Liste von (Animation, Wiederholungen), bis zu 32 Einträge
upload(bundle, pin=a.pin)
