#!/usr/bin/env python3
"""
Video / GIF -> Animationsspeicher des Badges (Open-Source-Firmware, 240 KB, per Bluetooth).

Am Badge vorher BT-PAIRING wählen.

    .venv/bin/python app/video.py clip.mp4                          # ganzes Video in Originalgeschwindigkeit
    .venv/bin/python app/video.py clip.mp4 --start 1:05 -t 20       # Ausschnitt ab 1:05, 20 s lang
    .venv/bin/python app/video.py clip.mp4 --every 2                # jedes 2. Bild, gleiche Länge (halbe Bildrate)
    .venv/bin/python app/video.py clip.mp4 --every 4 --timelapse    # jedes 4. Bild im Originaltakt: 4x schneller
    .venv/bin/python app/video.py clip.mp4 --fit stretch            # ganzes Bild auf 44x11 gequetscht
    .venv/bin/python app/video.py clip.mp4 --invert                 # weiß <-> schwarz tauschen
    .venv/bin/python app/video.py clip.mp4 --preview                # nur Vorschau (video_preview.gif), nichts senden
    .venv/bin/python app/video.py clip.mp4 --pin 1234               # SECURITY am Badge an: angezeigte PIN

Passt es nicht in den Speicher, wird automatisch jedes N-te Bild genommen (N so klein wie möglich).
Bad Apple (3:39 min, 30 fps) passt komplett (ca. 64 KB).

Darstellung (--fit):
    letterbox  ganzes Bild, Seitenverhältnis bleibt, schmal in der Mitte (bei 4:3 ca. 15x11 px)
    crop       volle Breite 44 px, aus dem Bild wird ein waagerechter Streifen geschnitten (Standard)
    stretch    ganzes Bild auf 44x11 gequetscht

Die Version für die Hersteller-Firmware (feste Tempostufen, 336 Bilder) liegt in legacy/video.py.
"""
import argparse
import os
import subprocess
import sys

from PIL import Image

sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "tools"))
from anim_upload import CAPACITY, UploadError, build_bundle, frames_to_anim, upload  # noqa: E402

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


def read_frames(path, start, length, fit, crop_y):
    """Alle Bilder des Bereichs als Graustufen in Zielgröße (per ffmpeg)."""
    if fit == "stretch":
        vf = "scale=%d:%d:flags=area" % (W, H)
        size = (W, H)
    elif fit == "letterbox":
        vf = "scale=-2:%d:flags=area" % H
        size = None
    else:  # crop: auf Breite 44 skalieren, dann 11 px hohen Streifen ausschneiden
        vf = "scale=%d:-2:flags=area,crop=%d:%d:0:(ih-%d)*%f" % (W, W, H, H, crop_y)
        size = (W, H)
    if size is None:
        # Breite bei letterbox erst ermitteln
        probe = subprocess.run(["ffmpeg", "-v", "error", "-ss", str(start), "-i", path, "-frames:v", "1",
                                "-vf", vf + ",format=gray", "-f", "rawvideo", "-"], capture_output=True, check=True)
        size = (len(probe.stdout) // H, H)
    raw = subprocess.run(["ffmpeg", "-v", "error", "-ss", str(start), "-t", str(length), "-i", path,
                          "-vf", vf + ",format=gray", "-fps_mode", "passthrough", "-f", "rawvideo", "-"],
                         capture_output=True, check=True).stdout
    n = size[0] * size[1]
    return [Image.frombytes("L", size, raw[i:i + n]) for i in range(0, len(raw) - n + 1, n)]


def to_badge_frame(img, threshold, invert):
    """Graustufenbild -> 44x11-Frame (1 Bit), mittig."""
    frame = Image.new("L", (W, H), 0)
    bw = img.point(lambda v: 255 if (v >= threshold) != invert else 0)
    frame.paste(bw, ((W - img.width) // 2, 0))
    return frame


def main():
    p = argparse.ArgumentParser(description="Video/GIF in den Animationsspeicher des Badges (Open-Source-Firmware)")
    p.add_argument("file")
    p.add_argument("--start", default="0", help="Startzeit (Sekunden oder m:ss)")
    p.add_argument("-t", "--length", help="Länge in Sekunden (Standard: bis zum Ende)")
    p.add_argument("--every", type=int, metavar="N", help="nur jedes N-te Bild (Standard: alle, wenn sie passen)")
    p.add_argument("--timelapse", action="store_true", help="mit --every N: N-mal schneller abspielen")
    p.add_argument("--fit", choices=("crop", "letterbox", "stretch"), default="crop")
    p.add_argument("--crop-y", type=float, default=0.5, help="bei crop: 0 = oberer Rand, 0.5 = Mitte, 1 = unten")
    p.add_argument("--threshold", type=int, default=128, help="Helligkeitsschwelle 0..255")
    p.add_argument("--invert", action="store_true")
    p.add_argument("--preview", action="store_true", help="nur Vorschau schreiben")
    p.add_argument("--pin", help="SECURITY am Badge an: die PIN, die es nach BT-PAIRING zeigt")
    p.add_argument("--os", action="store_true", help=argparse.SUPPRESS)  # früher nötig, jetzt Standard
    a = p.parse_args()

    start = parse_time(a.start)
    rest = duration(a.file) - start
    length = min(float(a.length), rest) if a.length else rest
    src_fps = source_fps(a.file)
    imgs = [to_badge_frame(f, a.threshold, a.invert) for f in read_frames(a.file, start, length, a.fit, a.crop_y)]
    if not imgs:
        raise SystemExit("Keine Frames gelesen - Startzeit hinter dem Videoende?")

    every = a.every or 1
    while True:
        frames = imgs[::every]
        frame_us = 1e6 / src_fps * (1 if a.timelapse else every)
        bundle = build_bundle([(frames_to_anim(frames, frame_us), 1, os.path.splitext(os.path.basename(a.file))[0])])
        if len(bundle) <= CAPACITY or a.every:
            break
        every += 1
        print("Passt nicht (%.1f KB) - versuche jedes %d. Bild" % (len(bundle) / 1024, every))
    print("%d Frames à %.1f ms (%.1f s auf dem Badge, %.1f s Video), %.1f KB von %.0f KB"
          % (len(frames), frame_us / 1000, len(frames) * frame_us / 1e6, length,
             len(bundle) / 1024, CAPACITY / 1024))
    if len(bundle) > CAPACITY:
        raise SystemExit("Zu groß für den Speicher - größeres --every oder kürzeren Bereich (-t) wählen")

    if a.preview:
        out = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "video_preview.gif")
        big = [f.resize((W * 8, H * 8), Image.NEAREST).convert("RGB").quantize(palette=BW_PALETTE, dither=Image.Dither.NONE)
               for f in frames]
        big[0].save(out, save_all=True, append_images=big[1:], optimize=False, disposal=1,
                    duration=max(20, 10 * round(frame_us / 10000)), loop=0)  # GIF kennt nur 1/100 s
        print("Vorschau:", out)
        return
    try:
        upload(bundle, pin=a.pin)
    except UploadError as e:
        raise SystemExit(str(e))


if __name__ == "__main__":
    main()
