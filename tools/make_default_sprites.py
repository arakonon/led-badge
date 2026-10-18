#!/usr/bin/env python3
"""Standard-Start- und -Ladebild der Firmware erzeugen (ANIM v1 als C-Array).

Gilt, solange am Badge kein eigenes Start-/Ladebild gespeichert ist (Badge Studio, Ziel
Startbild/Ladebild, oder tools/anim_upload.py --target boot|charge).

- Ladebild: ein Crewmate aus einem Among-Us-GIF (Pixel unten fest eingetragen), so wie Badge Studio ihn
  umrechnet (Darstellung „Ganz“, Schwelle 50 %, invertiert, 4 Bilder à 100 ms), mittig in den
  Spalten 16-43 neben der Akkuanzeige
- Startbild: derselbe Crewmate hüpft einmal von links nach rechts über das Display

    .venv/bin/python tools/make_default_sprites.py [--gif docs/img/default_sprites.gif]

Schreibt firmware/src/res/default_sprites.c und .h (danach Firmware neu bauen).
"""
import argparse
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from anim_codec import decode, encode  # noqa: E402

W, H = 44, 11
CHARGE_X0 = 16          # wie CHARGE_SPRITE_COL in firmware/src/main.c
BOOT_STEP_US = 30_000   # Startbild: 1 Spalte je 30 ms
BOOT_HOP_EVERY = 3      # alle 3 Schritte das nächste Bild des Hüpfens

CREWMATE = [  # 11x11, # = LED an
    """
    ...........
    ...#####...
    ...######..
    ..###....#.
    .#####...#.
    .#########.
    .########..
    .########..
    ..########.
    ..########.
    ...........
    """, """
    ...........
    ...........
    ....####...
    ...######..
    ..####...#.
    .#####...#.
    .#########.
    .#########.
    .#########.
    ..########.
    ...........
    """, """
    ...........
    ...#####...
    ..#######..
    .####....#.
    .#########.
    .########..
    .########..
    .########..
    ..#######..
    ..#######..
    ...........
    """, """
    ...........
    ...#####...
    ..#######..
    .####....#.
    .#########.
    .########..
    .########..
    .########..
    ..#######..
    ..#######..
    ...........
    """]


def sprite_cols(art):
    rows = [r.strip() for r in art.strip().splitlines()]
    assert len(rows) == H and all(len(r) == len(rows[0]) for r in rows)
    return [sum(1 << y for y in range(H) if rows[y][x] == "#") for x in range(len(rows[0]))]


def place(cols, x0):
    """Sprite-Spalten an Spalte x0 in ein 44er-Bild setzen (was rausragt, fällt weg)."""
    frame = [0] * W
    for i, c in enumerate(cols):
        if 0 <= x0 + i < W:
            frame[x0 + i] = c
    return tuple(frame)


def charge_anim():
    sprites = [sprite_cols(a) for a in CREWMATE]
    x0 = CHARGE_X0 + (W - CHARGE_X0 - len(sprites[0])) // 2
    return encode([place(s, x0) for s in sprites], 100_000)


def boot_anim():
    sprites = [sprite_cols(a) for a in CREWMATE]
    sw = len(sprites[0])
    frames = [place(sprites[(k // BOOT_HOP_EVERY) % len(sprites)], x0)
              for k, x0 in enumerate(range(-sw, W + 1))]
    return encode(frames, BOOT_STEP_US)


def c_array(name, data):
    lines = [", ".join("0x%02x" % b for b in data[i:i + 12]) for i in range(0, len(data), 12)]
    return "const uint8_t %s[%d] = {\n\t%s,\n};\n" % (name, len(data), ",\n\t".join(lines))


def write_gif(path, anims):
    from PIL import Image
    S = 8
    imgs, durs = [], []
    for data in anims:
        frame_us, frames = decode(data)
        for f in frames:
            im = Image.new("RGB", (W * S, H * S), (10, 10, 10))
            for x in range(W):
                for y in range(H):
                    if f[x] >> y & 1:
                        im.paste((255, 59, 48), (x * S + 1, y * S + 1, x * S + S - 1, y * S + S - 1))
            imgs.append(im)
            durs.append(max(20, frame_us // 1000))
    imgs[0].save(path, save_all=True, append_images=imgs[1:], duration=durs, loop=0)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--gif", help="zusätzlich eine Vorschau als GIF schreiben (Startbild, dann 3× Ladebild)")
    a = p.parse_args()
    boot, charge = boot_anim(), charge_anim()
    src = HERE.parent / "firmware" / "src" / "res"
    (src / "default_sprites.h").write_text(
        "/* Neu fuer led-badge, Apache-2.0 wie die uebrige Firmware (siehe docs/firmware.md) */\n"
        "/* Erzeugt von tools/make_default_sprites.py, nicht von Hand aendern */\n"
        "#ifndef __DEFAULT_SPRITES_H__\n#define __DEFAULT_SPRITES_H__\n\n#include <stdint.h>\n\n"
        "// Standard-Start- und -Ladebild (ANIM v1), solange kein eigenes gespeichert ist\n"
        "extern const uint8_t default_boot_anim[%d];\nextern const uint8_t default_charge_anim[%d];\n\n"
        "#endif /* __DEFAULT_SPRITES_H__ */\n" % (len(boot), len(charge)))
    (src / "default_sprites.c").write_text(
        "/* Neu fuer led-badge, Apache-2.0 wie die uebrige Firmware (siehe docs/firmware.md) */\n"
        "/* Erzeugt von tools/make_default_sprites.py, nicht von Hand aendern */\n"
        '#include "default_sprites.h"\n\n' + c_array("default_boot_anim", boot) + "\n"
        + c_array("default_charge_anim", charge))
    print("Startbild: %d Bilder, %d B; Ladebild: %d Bilder, %d B -> %s"
          % (len(decode(boot)[1]), len(boot), len(decode(charge)[1]), len(charge), src / "default_sprites.c"))
    if a.gif:
        write_gif(a.gif, [boot] + [charge] * 3)
        print("Vorschau:", a.gif)


if __name__ == "__main__":
    main()
