# Beispiel: eigenes Bild per Pillow zeichnen und zusammen mit Text senden.
# Start: ~/led-badge/.venv/bin/python ~/led-badge/beispiel_eigener_code.py
from datetime import datetime
from PIL import Image, ImageDraw
from badge import Badge, text, image

img = Image.new("L", (44, 11), 0)        # 44x11 = genau ein Bildschirm
d = ImageDraw.Draw(img)
d.rectangle([0, 0, 43, 10], outline=255)  # Rahmen
d.line([0, 10, 43, 0], fill=255)          # Diagonale

with Badge() as b:
    b.send([image(img), text(datetime.now().strftime("%H:%M"))],
           mode=["fixed", "left"], speed=5, brightness=50)
