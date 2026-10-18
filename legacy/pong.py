#!/usr/bin/env python3
"""
Endlos-Pong als Animation (Modus 5) für das 11x44 LED-Badge.

Firmware-Grenzen (ausprobiert):
  * Animations-Frames sind 48 px breit (6 Byte-Spalten), sichtbar sind die linken 44.
  * Pro Nachricht zählt nur das untere Byte der Länge -> max. 42 Frames je Nachricht.
  * Bis zu 8 Nachrichten laufen nahtlos nacheinander -> max. 8 x 42 = 336 Frames (~30 s bei Tempo 8).

Ablauf einer Schleife: Aufschlag links, viele Ballwechsel mit wechselnden Winkeln, Bandenabprallern
und steigendem Tempo, am Ende verpasst der linke Schläger den Ball -> kurze Pause -> neuer Aufschlag
(= Frame 0). Die Bahnen werden aus Trefferpunkten berechnet, daher passt alles nahtlos.

    .venv/bin/python legacy/pong.py               # per USB senden (danach abstecken)
    .venv/bin/python legacy/pong.py --seed 7      # andere Partie
    .venv/bin/python legacy/pong.py --preview     # nur Vorschau schreiben (pong_preview.gif/.png)
"""
import argparse
import math
import os
import random

from PIL import Image

import sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "app"))  # badge.py
from badge import SPEED_FPS, Badge, BleBadge, image

W, H = 44, 11           # sichtbare Fläche
FRAME_W = 48            # Animations-Frames sind 48 px breit
FRAMES_PER_MSG = 42     # 42 * 6 = 252 Spalten < 256
MAX_FRAMES = 8 * FRAMES_PER_MSG
PADDLE = 3
X_LEFT, X_RIGHT = 1, W - 2   # Ball direkt vor den Schlägern (Schläger bei x=0 / x=43)
START_ROW = H // 2
PERIOD = 2 * (H - 1)    # Periode der entfalteten y-Koordinate
MAX_SLOPE = 0.8         # max. Zeilen pro Frame (sonst sieht der Ball "gesprungen" aus)
PAUSE = 10              # Frames ohne Ball nach dem Fehler



# feste Schwarz/Weiß-Palette für Vorschau-GIFs (sonst vertauscht Pillow bei einfarbigen Frames die Farben)
BW_PALETTE = Image.new("P", (1, 1))
BW_PALETTE.putpalette([0, 0, 0, 255, 255, 255] + [0] * 762)

def reflect(u):
    """Entfaltete y-Koordinate -> echte Zeile 0..H-1 (Abprallen an Ober-/Unterkante)."""
    u = u % PERIOD
    return u if u <= H - 1 else PERIOD - u


def unfolded_target(row_from, row_to, bounces):
    """Entfaltete Zielkoordinate für einen Weg row_from -> row_to mit genau `bounces` Wandabprallern."""
    cands = []
    for m in range(-3, 4):
        for u in (row_to + m * PERIOD, -row_to + m * PERIOD):
            lo, hi = sorted((row_from, u))
            n = sum(1 for k in range(-6, 7) for wall in (k * PERIOD, k * PERIOD + H - 1) if lo < wall < hi)
            if n == bounces and reflect(u) == row_to:
                cands.append(u)
    return min(cands, key=lambda u: abs(u - row_from)) if cands else None


def path(row_from, u_end, frames, extra=0):
    """y-Zeilen für t = 1 .. frames+extra entlang der Geraden row_from -> u_end."""
    return [reflect(round(row_from + (u_end - row_from) * t / frames)) for t in range(1, frames + extra + 1)]


def ease(f):
    return (1 - math.cos(math.pi * min(max(f, 0), 1))) / 2


def paddle_track(waypoints, n):
    """Schläger-Mitte pro Frame, weich zwischen periodischen Wegpunkten (frame, zeile) interpoliert."""
    wps = sorted(waypoints)
    out = []
    for t in range(n):
        prev = max([w for w in wps if w[0] <= t], default=(wps[-1][0] - n, wps[-1][1]))
        nxt = min([w for w in wps if w[0] > t], default=(wps[0][0] + n, wps[0][1]))
        f = ease((t - prev[0]) / (nxt[0] - prev[0]) * 1.25 - 0.1)
        c = round(prev[1] + (nxt[1] - prev[1]) * f)
        out.append(min(max(c, 1), H - 2))
    return out


def clamp_paddle(c):
    return min(max(c, 1), H - 2)


def plan_rally(rng, row_from, frames):
    """Zufälliges Ziel + Abpraller, das bei `frames` Frames nicht zu steil ist."""
    for _ in range(200):
        row_to = rng.randrange(H)
        if abs(row_to - row_from) < 2 and rng.random() < 0.7:
            continue        # meist sichtbare Richtungswechsel
        bounces = rng.choice((0, 0, 1, 1, 2))
        u = unfolded_target(row_from, row_to, bounces)
        if u is not None and abs(u - row_from) / frames <= MAX_SLOPE:
            return row_to, u
    return row_from, row_from


def plan(seed, max_frames):
    """Liste der Ballwechsel: (start_row, end_row, u_end, frames). Ungerade Anzahl -> letzter endet rechts."""
    rng = random.Random(seed)
    miss_frames = 16
    budget = max_frames - (miss_frames + 2 + PAUSE)
    # Tempo-Verlauf: ruhig anfangen, schneller werden
    lens = []
    while sum(lens) < budget:
        progress = sum(lens) / budget
        lo, hi = (22, 30) if progress < 0.3 else (17, 25) if progress < 0.7 else (13, 19)
        lens.append(rng.randint(lo, hi))
    while sum(lens) > budget or len(lens) % 2 == 0:
        lens.pop()
    for i in range(budget - sum(lens)):     # Restframes verteilen
        lens[i % len(lens)] += 1

    rallies, row = [], START_ROW
    for f in lens:
        row_to, u = plan_rally(rng, row, f)
        rallies.append((row, row_to, u, f))
        row = row_to
    # Fehler: Ball fliegt nach links durch
    row_to, u = plan_rally(rng, row, miss_frames)
    miss = (row, row_to, u, miss_frames)
    return rallies, miss, rng


def build_frames(seed=3, max_frames=MAX_FRAMES):
    rallies, miss, rng = plan(seed, max_frames)
    balls = []                  # (x, y) oder None pro Frame
    hits = {0: [], 1: []}       # Schläger 0 = links, 1 = rechts: (frame, schlägermitte)
    side = 0
    for row_from, row_to, u, frames in rallies:
        hits[side].append((len(balls), clamp_paddle(row_from + rng.choice((-1, 0, 0, 1)))))
        ys = [row_from] + path(row_from, u, frames)
        x0, x1 = (X_LEFT, X_RIGHT) if side == 0 else (X_RIGHT, X_LEFT)
        for k in range(frames):          # Trefferpunkt = erster Frame des nächsten Wechsels
            balls.append((round(x0 + (x1 - x0) * k / frames), ys[k]))
        side = 1 - side
    assert side == 1

    # Fehler des linken Schlägers: rechter schlägt, Ball fliegt links aus dem Feld
    row_from, row_to, u, frames = miss
    hits[1].append((len(balls), clamp_paddle(row_from)))
    ys = [row_from] + path(row_from, u, frames, extra=2)
    for k in range(frames + 3):
        x = round(X_RIGHT + (X_LEFT - X_RIGHT) * k / frames)
        balls.append((x, ys[k]) if x >= 0 else None)
    miss_frame = len(balls) - 3
    wrong = clamp_paddle(row_to + 4 if row_to < H // 2 else row_to - 4)
    hits[0].append((miss_frame, wrong))          # Schläger fährt in die falsche Ecke
    balls += [None] * (PAUSE - 1)
    n = len(balls)
    hits[1].append((n - PAUSE // 2, H // 2))     # rechter geht in der Pause zur Mitte

    # Zwischen den eigenen Treffern fährt der Schläger etwas zur Mitte zurück
    tracks = []
    for s in (0, 1):
        hs = sorted(hits[s])
        wps = list(hs)
        for (t1, r1), (t2, r2) in zip(hs, hs[1:] + [(hs[0][0] + n, hs[0][1])]):
            if t2 - t1 > 20:
                wps.append(((t1 + (t2 - t1) // 2) % n, round((r1 + H // 2) / 2)))
        tracks.append(paddle_track(wps, n))

    frames = []
    for t, ball in enumerate(balls):
        img = Image.new("L", (FRAME_W, H), 0)
        px = img.load()
        for dy in range(-(PADDLE // 2), PADDLE // 2 + 1):
            px[0, tracks[0][t] + dy] = 255
            px[W - 1, tracks[1][t] + dy] = 255
        if ball:
            px[ball[0], ball[1]] = 255
        frames.append(img)
    assert len(frames) <= MAX_FRAMES, len(frames)
    return frames


def strip(frames):
    s = Image.new("L", (FRAME_W * len(frames), H))
    for i, f in enumerate(frames):
        s.paste(f, (i * FRAME_W, 0))
    return s


def messages(frames):
    """Frames auf Nachrichten mit je max. 42 Frames verteilen."""
    return [image(strip(frames[i:i + FRAMES_PER_MSG])) for i in range(0, len(frames), FRAMES_PER_MSG)]


def preview(frames, path_):
    big = [f.crop((0, 0, W, H)).resize((W * 8, H * 8), Image.NEAREST).convert("RGB").quantize(palette=BW_PALETTE, dither=Image.Dither.NONE)
           for f in frames]
    big[0].save(path_ + ".gif", save_all=True, append_images=big[1:], optimize=False, disposal=1, duration=67, loop=0)
    sel = frames[::6]
    cols = 6
    sheet = Image.new("L", (cols * (W * 4 + 4), ((len(sel) + cols - 1) // cols) * (H * 4 + 4)), 40)
    for i, f in enumerate(sel):
        sheet.paste(f.crop((0, 0, W, H)).resize((W * 4, H * 4), Image.NEAREST),
                    ((i % cols) * (W * 4 + 4), (i // cols) * (H * 4 + 4)))
    sheet.save(path_ + ".png")


def main():
    p = argparse.ArgumentParser(description="Endlos-Pong aufs LED-Badge")
    p.add_argument("--ble", action="store_true",
                   help="per Bluetooth statt USB (vorher BT-Knopf am Badge drücken)")
    p.add_argument("-s", "--speed", type=int, default=8, help="Animationsgeschwindigkeit 1..8 (8 = am schnellsten)")
    p.add_argument("-B", "--brightness", type=int, default=100)
    p.add_argument("--seed", type=int, default=3, help="Zufallszahl für eine andere Partie")
    p.add_argument("--frames", type=int, default=MAX_FRAMES, help="max. Frames (<= %d)" % MAX_FRAMES)
    p.add_argument("--preview", action="store_true", help="nur Vorschau schreiben, nichts senden")
    a = p.parse_args()

    frames = build_frames(a.seed, min(a.frames, MAX_FRAMES))
    msgs = messages(frames)
    print("%d Frames in %d Nachrichten, %d Bytes, Schleife ~%.1f s bei Tempo %d"
          % (len(frames), len(msgs), 64 + len(frames) * 66, len(frames) / SPEED_FPS[a.speed], a.speed))
    if a.preview:
        out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "pong_preview")
        preview(frames, out)
        print("Vorschau:", out + ".gif /", out + ".png")
        return
    opts = dict(speed=a.speed, mode="animation", brightness=a.brightness)
    if a.ble:
        print("Suche Badge per Bluetooth - Knopf am Badge drücken ...")
        BleBadge().send(msgs, **opts)
    else:
        with Badge() as b:
            b.send(msgs, **opts)
    print("Pong gesendet - Badge abstecken.")


if __name__ == "__main__":
    main()
