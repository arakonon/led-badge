#!/usr/bin/env python3
"""Animationsformat „ANIM v1“ für die Wiedergabe aus dem Code-Flash des Badges.

    .venv/bin/python tools/anim_codec.py clip.mp4 -o clip.anim
    .venv/bin/python tools/anim_codec.py clip.mp4 --fit crop --every 2 -o clip.anim

Aufbau (Zahlen little endian):
    0   4  Magic "ANIM"
    4   2  Version (1)
    6   2  Kopfgröße (16)
    8   4  Anzahl Frames
    12  4  Frame-Dauer in µs
    16  …  Bitstrom, MSB zuerst

Frame-Codes im Bitstrom (2 Bit), Pixelreihenfolge „Schlangenlinie“: Spalte für Spalte,
gerade Spalten von oben nach unten, ungerade von unten nach oben (484 Pixel):
    00  XOR zum vorigen Frame: n = EG(4) geänderte Pixel, dann n Abstände EG(3)
        (Position = vorige Position + Abstand + 1, Start bei −1)
    01  Ganzes Frame als Lauflängen EG(2), abwechselnd aus/an, beginnend mit aus
    10  Wiederholung: voriges Frame steht EG(2) + 1 Frames lang
    11  reserviert
EG(k) = Exp-Golomb mit k Bits: Elias-Gamma von (v >> k) + 1, dann die k unteren Bits.
Das Frame vor dem ersten ist schwarz. Am Ende fängt die Wiedergabe von vorn an.
"""
import argparse
import pickle
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
W, H = 44, 11


def load_frames(path, fit, crop_y, threshold, invert):
    """Alle Bilder eines Videos/GIFs als 44×11-Frames (Tupel von 44 Spalten, Bit y = Zeile y).
    Das Ergebnis wird in .cache/ zwischengespeichert."""
    cache = ROOT / ".cache" / ("frames_%s_%s_%s_%d_%d.pkl" % (Path(path).stem, fit, crop_y, threshold, invert))
    if cache.exists():
        return pickle.loads(cache.read_bytes())
    sys.path.insert(0, str(ROOT / "app"))
    from video import read_frames
    imgs = read_frames(path, 0, 10 ** 6, fit, crop_y)
    frames = []
    for img in imgs:
        if img.size != (W, H):  # letterbox: mittig in 44 px
            from PIL import Image
            canvas = Image.new("L", (W, H), 255 if invert else 0)
            canvas.paste(img, ((W - img.width) // 2, 0))
            img = canvas
        g = img.load()
        frames.append(tuple(sum(1 << y for y in range(H) if (g[x, y] >= threshold) != invert)
                            for x in range(W)))
    cache.parent.mkdir(exist_ok=True)
    cache.write_bytes(pickle.dumps(frames))
    return frames
NPIX = W * H
MAGIC = b"ANIM"
VERSION = 1
HEADER = struct.Struct("<4sHHII")
K_XOR, K_RLE, K_REP, K_COUNT = 3, 2, 2, 4
OP_XOR, OP_RLE, OP_REPEAT = 0, 1, 2


def pixel_xy(i):
    x, yy = divmod(i, H)
    return x, (yy if x % 2 == 0 else H - 1 - yy)


ORDER = [pixel_xy(i) for i in range(NPIX)]


def scan(f):
    return [(f[x] >> y) & 1 for x, y in ORDER]


def unscan(bits):
    cols = [0] * W
    for (x, y), b in zip(ORDER, bits):
        cols[x] |= b << y
    return tuple(cols)


class BitWriter:
    def __init__(self):
        self.bits = []

    def put(self, v, n):
        self.bits.extend((v >> (n - 1 - i)) & 1 for i in range(n))

    def gamma(self, v):
        n = v.bit_length()
        self.bits.extend([0] * (n - 1))
        self.put(v, n)

    def eg(self, v, k):
        self.gamma((v >> k) + 1)
        self.put(v & ((1 << k) - 1), k)

    def tobytes(self):
        b = self.bits + [0] * (-len(self.bits) % 8)
        return bytes(sum(b[i + j] << (7 - j) for j in range(8)) for i in range(0, len(b), 8))


class BitReader:
    def __init__(self, data):
        self.data, self.pos = data, 0

    def bit(self):
        v = (self.data[self.pos >> 3] >> (7 - (self.pos & 7))) & 1
        self.pos += 1
        return v

    def get(self, n):
        v = 0
        for _ in range(n):
            v = (v << 1) | self.bit()
        return v

    def gamma(self):
        z = 0
        while not self.bit():
            z += 1
        return (1 << z) | self.get(z)

    def eg(self, k):
        return ((self.gamma() - 1) << k) | self.get(k)


def runs(bits):
    out, cur, n = [], 0, 0
    for b in bits:
        if b == cur:
            n += 1
        else:
            out.append(n)
            cur, n = b, 1
    out.append(n)
    return out


def enc_xor(w, prev_bits, bits):
    pos = [i for i in range(NPIX) if prev_bits[i] != bits[i]]
    w.put(OP_XOR, 2)
    w.eg(len(pos), K_COUNT)
    last = -1
    for p in pos:
        w.eg(p - last - 1, K_XOR)
        last = p


def enc_rle(w, bits):
    w.put(OP_RLE, 2)
    for r in runs(bits):
        w.eg(r, K_RLE)


def encode(frames, frame_us):
    w = BitWriter()
    prev = scan((0,) * W)
    i = 0
    while i < len(frames):
        bits = scan(frames[i])
        if bits == prev:
            n = 1
            while i + n < len(frames) and frames[i + n] == frames[i]:
                n += 1
            w.put(OP_REPEAT, 2)
            w.eg(n - 1, K_REP)
            i += n
            continue
        a, b = BitWriter(), BitWriter()
        enc_xor(a, prev, bits)
        enc_rle(b, bits)
        w.bits.extend(a.bits if len(a.bits) <= len(b.bits) else b.bits)
        prev = bits
        i += 1
    return HEADER.pack(MAGIC, VERSION, HEADER.size, len(frames), frame_us) + w.tobytes()


def decode(data):
    magic, version, hsize, nframes, frame_us = HEADER.unpack_from(data)
    assert magic == MAGIC and version == VERSION
    r = BitReader(data[hsize:])
    cur = [0] * NPIX
    out = []
    while len(out) < nframes:
        op = r.get(2)
        if op == OP_XOR:
            pos = -1
            for _ in range(r.eg(K_COUNT)):
                pos += r.eg(K_XOR) + 1
                cur[pos] ^= 1
            out.append(unscan(cur))
        elif op == OP_RLE:
            pos, val = 0, 0
            while pos < NPIX:
                n = r.eg(K_RLE)
                cur[pos:pos + n] = [val] * n
                pos += n
                val ^= 1
            out.append(unscan(cur))
        elif op == OP_REPEAT:
            out.extend([unscan(cur)] * (r.eg(K_REP) + 1))
        else:
            raise ValueError("unbekannter Frame-Code %d bei Frame %d" % (op, len(out)))
    return frame_us, out[:nframes]


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("file")
    p.add_argument("-o", "--out", required=True)
    p.add_argument("--fit", choices=("crop", "letterbox", "stretch"), default="stretch")
    p.add_argument("--crop-y", type=float, default=0.5)
    p.add_argument("--threshold", type=int, default=128)
    p.add_argument("--invert", action="store_true")
    p.add_argument("--every", type=int, default=1, help="nur jedes N-te Bild")
    p.add_argument("--fps", type=float, default=30.0, help="Bildrate des Quellvideos")
    a = p.parse_args()

    frames = load_frames(a.file, a.fit, a.crop_y, a.threshold, a.invert)[::a.every]
    frame_us = round(1e6 * a.every / a.fps)
    data = encode(frames, frame_us)
    _, back = decode(data)
    if back != frames:
        bad = next(i for i, (x, y) in enumerate(zip(back, frames)) if x != y)
        sys.exit("Fehler: Decoder weicht ab ab Frame %d" % bad)
    Path(a.out).write_bytes(data)
    print("%s: %d Frames à %.2f ms (%.1f s), %d B (%.1f B/Frame), Decoder-Probe OK"
          % (a.out, len(frames), frame_us / 1000, len(frames) * frame_us / 1e6, len(data),
             len(data) / len(frames)))


if __name__ == "__main__":
    main()
