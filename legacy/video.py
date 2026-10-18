#!/usr/bin/env python3
"""
Video / GIF -> Animation fürs 11x44 LED-Badge (Modus 5, bis 8 x 42 = 336 Frames).

    .venv/bin/python legacy/video.py clip.mp4                          # volles Tempo, so viel vom Clip wie passt (~22 s)
    .venv/bin/python legacy/video.py clip.mp4 -t 60                    # 60 s -> schnellstes Tempo, bei dem alles passt
    .venv/bin/python legacy/video.py clip.mp4 --all                    # Zeitraffer: ganzes Video, jedes N-te Bild (N automatisch)
    .venv/bin/python legacy/video.py clip.mp4 --every 10 --start 1:00  # Zeitraffer: jedes 10. Bild ab 1:00, so weit es passt
    .venv/bin/python legacy/video.py clip.mp4 --start 1:05 -t 20       # Ausschnitt ab 1:05, 20 s lang
    .venv/bin/python legacy/video.py clip.mp4 --fit crop --crop-y 0.4  # Bild auf volle Breite, Streifen etwas über der Mitte
    .venv/bin/python legacy/video.py clip.mp4 --invert                 # weiß <-> schwarz tauschen
    .venv/bin/python legacy/video.py clip.mp4 --preview                # nur Vorschau (video_preview.gif), nichts senden

Darstellung (--fit):
    letterbox  ganzes Bild, Seitenverhältnis bleibt, schmal in der Mitte (bei 4:3 ca. 15x11 px)
    crop       volle Breite 44 px, aus dem Bild wird ein waagerechter Streifen geschnitten (Standard)
    stretch    ganzes Bild auf 44x11 gequetscht

Bildraten je Tempo: an diesem Badge gemessen, siehe SPEED_TICKS in app/badge.py (Tempo 8 = ~11,4 Bilder/s).
"""
import argparse
import sys
import os
import subprocess

from PIL import Image

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "app"))  # badge.py
from badge import SPEED_FPS, Badge, BleBadge, image
from pong import FRAME_W, FRAMES_PER_MSG, MAX_FRAMES, messages

W, H = 44, 11



# feste Schwarz/Weiß-Palette für Vorschau-GIFs (sonst vertauscht Pillow bei einfarbigen Frames die Farben)
BW_PALETTE = Image.new("P", (1, 1))
BW_PALETTE.putpalette([0, 0, 0, 255, 255, 255] + [0] * 762)

def parse_time(s):
    """'75', '1:15' oder '0:01:15' -> Sekunden."""
    sec = 0.0
    for part in str(s).split(":"):
        sec = sec * 60 + float(part)
    return sec


def duration(path):
    out = subprocess.run(["ffprobe", "-v", "error", "-show_entries", "format=duration",
                          "-of", "default=nw=1:nk=1", path], capture_output=True, text=True, check=True)
    return float(out.stdout.strip())


def source_fps(path):
    out = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
                          "stream=r_frame_rate", "-of", "default=nw=1:nk=1", path],
                         capture_output=True, text=True, check=True)
    num, den = out.stdout.strip().split("/")
    return float(num) / float(den)


def read_frames(path, start, length, fps, fit, crop_y, every=None):
    """Holt Graustufen-Frames in Zielgröße per ffmpeg.
    every=N: statt mit fester Bildrate abzutasten, jedes N-te Originalbild behalten."""
    if fit == "stretch":
        vf = "scale=%d:%d:flags=area" % (W, H)
        size = (W, H)
    elif fit == "letterbox":
        vf = "scale=-2:%d:flags=area" % H
        size = None
    else:  # crop: auf Breite 44 skalieren, dann 11 px hohen Streifen ausschneiden
        vf = ("scale=%d:-2:flags=area,crop=%d:%d:0:(ih-%d)*%f" % (W, W, H, H, crop_y))
        size = (W, H)
    pick = "select='not(mod(n\\,%d))'" % every if every else "fps=%f" % fps
    cmd = ["ffmpeg", "-v", "error", "-ss", str(start), "-t", str(length), "-i", path,
           "-vf", "%s,%s,format=gray" % (pick, vf)] + (["-fps_mode", "passthrough"] if every else []) + \
          ["-f", "rawvideo", "-"]
    if size is None:
        # Breite bei letterbox erst ermitteln
        probe = subprocess.run(["ffmpeg", "-v", "error", "-ss", str(start), "-i", path, "-frames:v", "1",
                                "-vf", vf + ",format=gray", "-f", "rawvideo", "-"], capture_output=True, check=True)
        size = (len(probe.stdout) // H, H)
    raw = subprocess.run(cmd, capture_output=True, check=True).stdout
    n = size[0] * size[1]
    return [Image.frombytes("L", size, raw[i:i + n]) for i in range(0, len(raw) - n + 1, n)]


def to_badge_frame(img, threshold, invert):
    """Graustufenbild -> 48x11-Frame (1 Bit), mittig."""
    frame = Image.new("L", (FRAME_W, H), 0)
    bw = img.point(lambda v: 255 if (v >= threshold) != invert else 0)
    frame.paste(bw, ((W - img.width) // 2, 0))
    return frame


def main():
    p = argparse.ArgumentParser(description="Video/GIF als Animation aufs LED-Badge")
    p.add_argument("file")
    p.add_argument("--start", default="0", help="Startzeit (Sekunden oder m:ss)")
    p.add_argument("-t", "--length", help="Länge in Sekunden (Standard: so viel wie passt bzw. bei --all bis zum Ende)")
    p.add_argument("--every", type=int, metavar="N", help="Zeitraffer: nur jedes N-te Originalbild behalten")
    p.add_argument("--realtime", action="store_true",
                   help="Zeitraffer in Originallänge: Tempo + Auslassung so wählen, dass der Bereich so lange läuft wie im Video")
    p.add_argument("--all", action="store_true",
                   help="Zeitraffer: N automatisch so wählen, dass der ganze Bereich in %d Frames passt" % MAX_FRAMES)
    p.add_argument("-s", "--speed", type=int, help="Tempo 1..8 (Standard: schnellstes, bei dem der Clip ganz passt)")
    p.add_argument("--fit", choices=("crop", "letterbox", "stretch"), default="crop")
    p.add_argument("--crop-y", type=float, default=0.5, help="bei crop: 0 = oberer Rand, 0.5 = Mitte, 1 = unten")
    p.add_argument("--threshold", type=int, default=128, help="Helligkeitsschwelle 0..255")
    p.add_argument("--invert", action="store_true")
    p.add_argument("--ble", action="store_true", help="per Bluetooth statt USB")
    p.add_argument("--preview", action="store_true", help="nur Vorschau schreiben")
    a = p.parse_args()

    start = parse_time(a.start)
    rest = duration(a.file) - start
    length = min(float(a.length), rest) if a.length else rest
    every = a.every

    if a.realtime or a.all or every:
        # Zeitraffer: Bereich bleibt vollständig, es werden Bilder ausgelassen
        src_fps = source_fps(a.file)
        src_frames = int(length * src_fps)
        if a.realtime:
            # schnellstes Tempo, bei dem jedes N-te Bild (N = Quell-fps / Badge-fps) noch in den Speicher passt
            for sp in sorted(SPEED_FPS, reverse=True):
                n = max(1, round(src_fps / SPEED_FPS[sp]))
                if src_frames / n <= MAX_FRAMES and (a.speed is None or sp == a.speed):
                    every, a.speed = n, sp
                    break
            else:
                raise SystemExit("Bereich zu lang für Echtzeit - kürzeren Bereich wählen (-t)")
        elif a.all:
            every = max(1, -(-src_frames // MAX_FRAMES))
        if src_frames / every > MAX_FRAMES:
            length = MAX_FRAMES * every / src_fps
            print("Hinweis: mit jedem %d. Bild passen nur %.1f s - Bereich wird gekürzt (--all nimmt alles)"
                  % (every, length))
        speed = a.speed or 8
        fps = SPEED_FPS[speed]
        frames = [to_badge_frame(f, a.threshold, a.invert)
                  for f in read_frames(a.file, start, length, None, a.fit, a.crop_y, every)][:MAX_FRAMES]
        print("Zeitraffer: jedes %d. von %d Bildern -> %d Frames, %.1f s Video in ~%.1f s auf dem Badge "
              "(Tempo %d, ~%.1fx schneller)"
              % (every, src_frames, len(frames), length, len(frames) / fps, speed,
                 fps * every / src_fps))
    else:
        speed = a.speed
        if speed is None:
            if a.length:
                # Länge vorgegeben -> schnellstes Tempo, bei dem sie ganz passt
                fitting = [s for s in SPEED_FPS if SPEED_FPS[s] * length <= MAX_FRAMES]
                speed = max(fitting) if fitting else 1
            else:
                # keine Länge -> flüssig abspielen, so viel wie passt
                speed = 8
        fps = SPEED_FPS[speed]
        if fps * length > MAX_FRAMES:
            length = MAX_FRAMES / fps
            print("Hinweis: bei Tempo %d passen nur %.1f s - Clip wird gekürzt (für alles: --all)" % (speed, length))
        frames = [to_badge_frame(f, a.threshold, a.invert)
                  for f in read_frames(a.file, start, length, fps, a.fit, a.crop_y)][:MAX_FRAMES]
        print("%d Frames, Tempo %d (~%.1f Bilder/s), %.1f s Video ab %.1f s"
              % (len(frames), speed, fps, len(frames) / fps, start))
    if not frames:
        raise SystemExit("Keine Frames gelesen - Startzeit hinter dem Videoende?")
    print("%d Nachrichten, %d Bytes" % (-(-len(frames) // FRAMES_PER_MSG), 64 + len(frames) * 66))

    if a.preview:
        out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "video_preview.gif")
        big = [f.crop((0, 0, W, H)).resize((W * 8, H * 8), Image.NEAREST).convert("RGB").quantize(palette=BW_PALETTE, dither=Image.Dither.NONE)
           for f in frames]
        big[0].save(out, save_all=True, append_images=big[1:], optimize=False, disposal=1, duration=10 * round(100 / fps), loop=0)  # GIF kennt nur 1/100 s
        print("Vorschau:", out)
        return

    msgs = messages(frames)
    opts = dict(speed=speed, mode="animation")
    if a.ble:
        print("Suche Badge per Bluetooth - Knopf am Badge drücken ...")
        BleBadge().send(msgs, **opts)
    else:
        with Badge() as b:
            b.send(msgs, **opts)
    print("Gesendet - Badge abstecken.")


if __name__ == "__main__":
    main()
