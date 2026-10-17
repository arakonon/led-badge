#!/usr/bin/env python3
"""Vergleicht Kompressionsverfahren für Animationen im Badge-Format (44 Spalten × 11 Bit).

    ~/led-badge/.venv/bin/python ~/led-badge/tools/codec_study.py ~/led-badge/BadApple.mp4 --fit stretch

Liest alle Originalbilder (jedes Bild, keine Neuabtastung), bringt sie auf 44×11 Schwarz/Weiß und
rechnet die Größe für mehrere Verfahren aus. Alle Verfahren hier lassen sich auf dem Badge mit
wenig RAM (ein vorheriges Frame, 88 B) Frame für Frame entpacken. zlib/lzma nur als Vergleich.
"""
import argparse
import lzma
import pickle
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))

W, H = 44, 11
CAPACITY = 0x40000  # 256 KB Code-Flash ab 0x30000


def load_frames(path, fit, crop_y, threshold, invert):
    cache = Path(__file__).resolve().parent / (".frames_%s_%s_%s_%d_%d.pkl" % (
        Path(path).stem, fit, crop_y, threshold, invert))
    if cache.exists():
        return pickle.loads(cache.read_bytes())
    from video import read_frames
    imgs = read_frames(path, 0, 10 ** 6, None, fit, crop_y, every=1)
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
    cache.write_bytes(pickle.dumps(frames))
    return frames


# ---- Bit-Hilfen ----

class Bits:
    def __init__(self):
        self.n = 0

    def put(self, nbits):
        self.n += nbits

    def gamma(self, v):  # Elias-Gamma für v >= 1
        self.n += 2 * v.bit_length() - 1

    def expgolomb(self, v, k):  # v >= 0
        self.gamma((v >> k) + 1)
        self.n += k

    @property
    def nbytes(self):
        return (self.n + 7) // 8


def bits_colmajor(f):
    return [(f[x] >> y) & 1 for x in range(W) for y in range(H)]


def bits_serpentine(f):
    """Spaltenweise, abwechselnd runter und rauf: hält Läufe über Spaltengrenzen zusammen."""
    out = []
    for x in range(W):
        ys = range(H) if x % 2 == 0 else range(H - 1, -1, -1)
        out.extend((f[x] >> y) & 1 for y in ys)
    return out


def runs(bits):
    """Längen abwechselnder Läufe, beginnend mit 0-Bits (erster Lauf darf 0 sein)."""
    out, cur, n = [], 0, 0
    for b in bits:
        if b == cur:
            n += 1
        else:
            out.append(n)
            cur, n = b, 1
    out.append(n)
    return out


def zero_gaps(bits):
    """Abstände zwischen 1-Bits (für dünn besetzte XOR-Bilder) plus Rest."""
    out, n = [], 0
    for b in bits:
        if b:
            out.append(n)
            n = 0
        else:
            n += 1
    return out, n


# ---- Verfahren ----

def size_raw(frames):
    return len(frames) * ((W * H + 7) // 8)


def size_fb(frames):
    return len(frames) * W * 2


def cost_rle(bits, k):
    b = Bits()
    for r in runs(bits):
        b.expgolomb(r, k)
    return b.n


def cost_xor_gaps(prev, cur, scan, k):
    x = [a ^ b for a, b in zip(scan(prev), scan(cur))]
    gaps, _ = zero_gaps(x)
    b = Bits()
    b.expgolomb(len(gaps), 4)  # Anzahl geänderter Pixel
    for g in gaps:
        b.expgolomb(g, k)
    return b.n


def cost_col_delta(prev, cur):
    changed = [x for x in range(W) if prev[x] != cur[x]]
    return W + 11 * len(changed)  # 44-Bit-Maske + geänderte Spalten roh


def per_frame_best(frames, scan, k_rle, k_xor):
    """Je Frame das kürzeste von: Wiederholung, Spalten-Delta, XOR-Lücken, Intra-RLE, roh.
    2 Bit Kopf je Frame (plus Wiederholungen als Lauf zusammengefasst)."""
    total = 0
    prev = (0,) * W
    stats = {"repeat": 0, "coldelta": 0, "xor": 0, "rle": 0, "raw": 0}
    repeat_run = 0
    for f in frames:
        if f == prev:
            repeat_run += 1
            stats["repeat"] += 1
            continue
        if repeat_run:
            b = Bits()
            b.put(2)
            b.expgolomb(repeat_run - 1, 2)
            total += b.n
            repeat_run = 0
        options = {
            "coldelta": cost_col_delta(prev, f),
            "xor": cost_xor_gaps(prev, f, scan, k_xor),
            "rle": cost_rle(scan(f), k_rle),
            "raw": W * H,
        }
        kind = min(options, key=options.get)
        stats[kind] += 1
        total += 2 + options[kind]
        prev = f
    if repeat_run:
        total += 2 + 8
    return (total + 7) // 8, stats


def pack_raw(frames):
    return b"".join(bytes(sum(bits_colmajor(f)[i + j] << j for j in range(8) if i + j < W * H)
                          for i in range(0, W * H, 8)) for f in frames)


def pack_xor(frames):
    out, prev = [], (0,) * W
    for f in frames:
        out.append(bytes(b for x in range(W) for b in ((prev[x] ^ f[x]) & 0xFF, (prev[x] ^ f[x]) >> 8)))
        prev = f
    return b"".join(out)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("file")
    p.add_argument("--fit", choices=("crop", "letterbox", "stretch"), default="stretch")
    p.add_argument("--crop-y", type=float, default=0.5)
    p.add_argument("--threshold", type=int, default=128)
    p.add_argument("--invert", action="store_true")
    p.add_argument("--every", type=int, default=1, help="nur jedes N-te Frame (30 fps / N)")
    a = p.parse_args()

    frames = load_frames(a.file, a.fit, a.crop_y, a.threshold, a.invert)[::a.every]
    n = len(frames)
    dups = sum(1 for i in range(1, n) if frames[i] == frames[i - 1])
    print("%s, fit=%s, %d Frames (%.1f fps), davon %d identisch mit dem vorigen"
          % (Path(a.file).name, a.fit, n, 30 / a.every, dups))
    print()

    def row(name, size, note=""):
        fits = min(n, int(n * CAPACITY / size)) if size else n
        print("%-34s %8d B  %6.1f B/Frame  %5.1f%%   in 256 KB: %5d Frames %s"
              % (name, size, size / n, 100 * size / size_raw(frames), fits, note))

    row("fb-Format (88 B, wie FTEST)", size_fb(frames))
    row("roh gepackt (60,5 B)", size_raw(frames))

    for scan_name, scan in (("spaltenweise", bits_colmajor), ("Schlangenlinie", bits_serpentine)):
        best = None
        for k in range(0, 4):
            s = sum(cost_rle(scan(f), k) for f in frames)
            if best is None or s < best[0]:
                best = (s, k)
        row("Intra-RLE %s (k=%d)" % (scan_name, best[1]), (best[0] + 7) // 8 + n // 4)

    for scan_name, scan in (("spaltenweise", bits_colmajor), ("Schlangenlinie", bits_serpentine)):
        best = None
        for k_rle in (1, 2):
            for k_xor in (1, 2, 3, 4):
                s, st = per_frame_best(frames, scan, k_rle, k_xor)
                if best is None or s < best[0]:
                    best = (s, k_rle, k_xor, st)
        s, k_rle, k_xor, st = best
        row("Bestes je Frame, %s" % scan_name, s,
            "(k=%d/%d; %s)" % (k_rle, k_xor, ", ".join("%s %d" % kv for kv in st.items())))

    print()
    raw = pack_raw(frames)
    xor = pack_xor(frames)
    row("Vergleich: zlib -9 auf roh", len(zlib.compress(raw, 9)))
    row("Vergleich: zlib -9 auf XOR-Delta", len(zlib.compress(xor, 9)))
    row("Vergleich: lzma auf XOR-Delta", len(lzma.compress(xor, preset=9 | lzma.PRESET_EXTREME)))


if __name__ == "__main__":
    main()
