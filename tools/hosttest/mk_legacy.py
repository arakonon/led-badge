#!/usr/bin/env python3
"""Erzeugt DataFlash-Abbilder im alten Format (wie badge.py sendet) fuer store_sim."""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "app"))
from badge import build, text  # noqa: E402

out = Path(sys.argv[1])
cases = {
    # 8 Nachrichten, alle Effekte, Blinken und Lauflicht gemischt
    "mix": dict(messages=[text(t) for t in ("Links", "Rechts", "Hoch", "Runter", "Fest :heart:",
                                            "AB", "Schnee", "Vorhang")],
                mode=[0, 1, 2, 3, 4, 5, 6, 7], speed=[1, 2, 3, 4, 5, 6, 7, 8],
                blink=[0, 0, 1, 0, 0, 1, 0, 0], ants=[0, 1, 0, 0, 1, 0, 0, 1]),
    "laser": dict(messages=[text("Laser"), text("x")], mode=[8, 0], speed=[4, 8]),
    # sehr lang, langsam, mit Lauflicht: passt nicht ganz in 256 KB -> wird gekuerzt
    "huge": dict(messages=[text("Lauflicht " * 200)], mode=0, speed=1, ants=1),
}
for name, kw in cases.items():
    data = build(**kw)
    img = data + b"\xff" * (0x8000 - len(data))
    (out / ("legacy_%s.bin" % name)).write_bytes(img[:0x8000])
    print(name, len(data), "B")
