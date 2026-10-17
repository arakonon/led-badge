#!/usr/bin/env python3
"""
Steuerung des 11x44 LED-Namensschilds (USB 0416:5020, WCH CH583) vom Mac aus.

Nutzt Schrift + Protokoll-Header aus fossasia/led-name-badge-ls32 (./upstream).
Übertragung per USB (hidapi, 64-Byte-Reports) oder Bluetooth LE (bleak,
Service FEE0 / Characteristic FEE1, 16-Byte-Pakete) - beides dasselbe Datenformat.
Es werden nur Nachrichten in den Speicher geschrieben (wie bei der App) -
die Firmware bleibt unangetastet.

CLI-Beispiele:
    badge.py "Hallo Welt"
    badge.py "Hallo" "Zweite Nachricht" -m 0,4 -s 5
    badge.py ":heart: Konrad" -B 50
    badge.py --image bild.png           (11 px hoch, Breite beliebig)
    badge.py --ble "Funk!"              (vorher am Badge Bluetooth-Knopf drücken)

Open-Source-Firmware (fossasia/badgemagic-firmware, ~/led-badge/firmware):
    badge.py --ble "Hallo"              (alter Weg geht weiter: der Badge wandelt beim Empfang um)
    badge.py --anim clip.anim film.mp4  (Animationsspeicher 256 KB, neues Protokoll, siehe tools/anim_upload.py)
    Am Badge vorher BT-PAIRING wählen. USB geht mit dieser Firmware nicht (upstream #152).

Python-API:
    from badge import Badge, BleBadge, text, image
    Badge().send([text("Hallo"), image(pil_img)], speed=5, mode=4)      # USB
    BleBadge().send([text("Hallo")], mode="fixed")                       # Bluetooth
"""
import argparse
import asyncio
import os
import sys
import time
from array import array
from datetime import datetime

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "upstream"))
from lednamebadge import SimpleTextAndIcons  # noqa: E402

VID, PID = 0x0416, 0x5020
BLE_SERVICE = "0000fee0-0000-1000-8000-00805f9b34fb"
BLE_CHAR = "0000fee1-0000-1000-8000-00805f9b34fb"
HEIGHT, WIDTH = 11, 44
# Ausprobierte Grenzen dieser Firmware (CH583, 0416:5020):
#  * max. 8 Nachrichten (keine versteckten weiteren Plätze im Header)
#  * Animationen (Modus 5): nur das untere Byte der Länge zählt -> max. 255 Spalten = 42 Frames je Nachricht
#  * 8 x 42 Frames (22,3 KB) laufen sauber - die 8-KB-Grenze aus upstream gilt hier nicht
MAX_MESSAGES = 8
MAX_ANIM_COLS = 255

# Anzeigedauer pro Animations-Frame: ganzzahlige Vielfache eines festen Takts (an diesem Badge gemessen,
# alle 8 Tempi mit der Stoppuhr, Modell trifft auf <= 2 %). Tempo 8 = 1 Takt = ~11,4 Bilder/s.
TICK_S = 0.08803
SPEED_TICKS = {1: 18, 2: 12, 3: 9, 4: 7, 5: 5, 6: 3, 7: 2, 8: 1}
SPEED_FPS = {sp: 1 / (TICK_S * n) for sp, n in SPEED_TICKS.items()}

# Open-Source-Firmware: Takt der Effekte = 200 ms - 25 ms * (Tempo - 1), Modus Animation zeigt jedes
# 44 px breite Bild 5 Takte lang (also 1000 ... 125 ms). Videos besser per --anim (beliebige Bildrate).
OS_TICK_MS = {sp: 200 - 25 * (sp - 1) for sp in range(1, 9)}
OS_ANIM_FRAME_MS = {sp: 5 * t for sp, t in OS_TICK_MS.items()}

MODES = {
    "left": 0, "right": 1, "up": 2, "down": 3, "fixed": 4,
    "animation": 5, "snow": 6, "curtain": 7, "laser": 8,
}


def text(s):
    """Text (mit :heart:-Icons usw.) -> (bitmap, spalten)."""
    return SimpleTextAndIcons().bitmap_text(s)


def image(img, threshold=128):
    """PIL-Image (11 px hoch) -> (bitmap, spalten). Helle Pixel = LED an."""
    img = img.convert("L")
    if img.height != HEIGHT:
        raise ValueError("Bild muss %d px hoch sein, ist %d" % (HEIGHT, img.height))
    cols = (img.width + 7) // 8
    buf = array("B")
    px = img.load()
    for col in range(cols):
        for row in range(HEIGHT):
            byte = 0
            for bit in range(8):
                x = col * 8 + bit
                if x < img.width and px[x, row] >= threshold:
                    byte |= 0x80 >> bit
            buf.append(byte)
    return buf, cols


def image_file(path, threshold=128):
    from PIL import Image
    with Image.open(path) as img:
        return image(img, threshold)


def header(lengths, speeds, modes, blinks, ants, brightness=100, date=None):
    """64-Byte-Protokollheader. Listen werden auf 8 Einträge mit dem letzten Wert aufgefüllt."""
    def fill(v, lo, hi):
        v = [min(max(int(x), lo), hi) for x in v]
        return v + [v[-1]] * (8 - len(v))
    speeds, modes = fill(speeds, 1, 8), fill(modes, 0, 8)
    blinks, ants = fill(blinks, 0, 1), fill(ants, 0, 1)
    date = date or datetime.now()

    h = [0] * 64
    h[0:4] = b"wang"
    h[5] = 0x40 if brightness <= 25 else 0x20 if brightness <= 50 else 0x10 if brightness <= 75 else 0x00
    for i in range(8):
        h[6] |= blinks[i] << i
        h[7] |= ants[i] << i
        h[8 + i] = 16 * (speeds[i] - 1) + modes[i]
    for i, n in enumerate(lengths):
        h[16 + 2 * i], h[17 + 2 * i] = n >> 8, n & 0xFF
    h[38:44] = [date.year % 100, date.month, date.day, date.hour, date.minute, date.second]
    return h


def build(messages, speed=4, mode=0, blink=0, ants=0, brightness=100):
    """messages: Liste von (bitmap, spalten) - max. 8 -> komplettes Datenpaket (Header + Bitmaps).
    speed 1..8, mode 0..8 (oder Name aus MODES), blink/ants 0/1, brightness 25/50/75/100.
    speed/mode/blink/ants dürfen auch Listen (pro Nachricht) sein."""
    if not 1 <= len(messages) <= MAX_MESSAGES:
        raise ValueError("1 bis %d Nachrichten erlaubt" % MAX_MESSAGES)

    def per_msg(v):
        v = v if isinstance(v, (list, tuple)) else [v]
        return [MODES.get(x, x) if isinstance(x, str) else int(x) for x in v]

    modes = per_msg(mode)
    for i, (_, cols) in enumerate(messages):
        if modes[min(i, len(modes) - 1)] == MODES["animation"] and cols > MAX_ANIM_COLS:
            raise ValueError("Animation %d hat %d Spalten - die Firmware schafft nur %d (= 42 Frames) je Nachricht"
                             % (i + 1, cols, MAX_ANIM_COLS))

    buf = array("B", header([m[1] for m in messages], per_msg(speed), modes,
                            per_msg(blink), per_msg(ants), brightness))
    for bitmap, _ in messages:
        buf.extend(bitmap)
    if len(buf) % 64:
        buf.extend([0] * (64 - len(buf) % 64))
    return bytes(buf)


class Badge:
    """Badge per USB."""

    def __init__(self, path=None):
        import hid
        if path is None:
            devs = hid.enumerate(VID, PID)
            if not devs:
                raise RuntimeError("Kein Badge (%04x:%04x) gefunden - per USB angesteckt und eingeschaltet?" % (VID, PID))
            path = devs[0]["path"]
        self.dev = hid.device()
        self.dev.open_path(path)

    def close(self):
        self.dev.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def send(self, messages, progress=None, **opts):
        """Parameter wie build(). progress(gesendet, gesamt) wird nach jedem Block aufgerufen."""
        buf = build(messages, **opts)
        for i in range(0, len(buf), 64):
            # erstes Byte = Report-ID 0
            if self.dev.write(bytes([0]) + buf[i:i + 64]) < 0:
                raise RuntimeError("USB-Schreibfehler bei Byte %d" % i)
            # Badge braucht Zeit, um jeden Block in den Flash zu schreiben - bei 10 ms
            # kamen nur die ersten ~1 KB an (wie im Original-Tool: 100 ms).
            time.sleep(0.1)
            if progress:
                progress(min(i + 64, len(buf)), len(buf))


class BleBadge:
    """Badge per Bluetooth LE. Am Badge muss vorher der Bluetooth-Empfang per Knopf aktiviert sein."""

    def __init__(self, address=None, timeout=30, pin=None):
        self.address = address
        self.timeout = timeout
        self.pin = pin  # Open-Source-Firmware mit SECURITY an: am Badge angezeigte PIN

    def send(self, messages, progress=None, **opts):
        """Parameter wie build(). progress(gesendet, gesamt) wird nach jedem Paket aufgerufen."""
        asyncio.run(self._send(build(messages, **opts), progress))

    async def _send(self, buf, progress=None):
        from bleak import BleakClient, BleakScanner
        if self.address:
            dev = await BleakScanner.find_device_by_address(self.address, timeout=self.timeout)
        else:
            dev = await BleakScanner.find_device_by_filter(
                lambda d, adv: BLE_SERVICE in [u.lower() for u in adv.service_uuids], timeout=self.timeout)
        if not dev:
            raise RuntimeError("Kein Badge per Bluetooth gefunden - Bluetooth-Knopf am Badge gedrückt?")
        async with BleakClient(dev) as client:
            if self.pin:
                pin = str(self.pin).strip()
                if len(pin) != 4 or not pin.isdigit():
                    raise RuntimeError("PIN muss 4 Ziffern haben (steht am Badge nach BT-PAIRING)")
                try:
                    await client.write_gatt_char(BLE_CHAR, pin.encode().ljust(16, b"\0"), response=True)
                except Exception:
                    raise RuntimeError("PIN falsch – bitte die Zahl verwenden, die der Badge gerade anzeigt")
            for i in range(0, len(buf), 16):
                try:
                    await client.write_gatt_char(BLE_CHAR, buf[i:i + 16], response=True)
                except Exception as e:
                    if i == 0 and not self.pin:
                        raise RuntimeError("Badge lehnt ab – ist SECURITY an? Dann die PIN angeben, "
                                           "die es nach BT-PAIRING zeigt (--pin)") from e
                    raise
                if progress:
                    progress(min(i + 16, len(buf)), len(buf))
        self.address = dev.address


def _ints(s):
    return [MODES[x.strip()] if x.strip() in MODES else int(x) for x in s.split(",")]


def main():
    p = argparse.ArgumentParser(description="11x44 LED-Badge per USB oder Bluetooth bespielen")
    p.add_argument("message", nargs="*", help="bis zu 8 Texte (Icons z.B. :heart: :happy: - Liste mit -l)")
    p.add_argument("-i", "--image", action="append", default=[], help="Bilddatei (11 px hoch) als zusätzliche Nachricht")
    p.add_argument("-s", "--speed", default="4", help="1..8, kommagetrennt pro Nachricht")
    p.add_argument("-m", "--mode", default="0",
                   help="0 links,1 rechts,2 hoch,3 runter,4 fest,5 animation,6 snow,7 vorhang,8 laser (oder Namen)")
    p.add_argument("-b", "--blink", default="0")
    p.add_argument("-a", "--ants", default="0", help="1 = Lauflicht-Rahmen")
    p.add_argument("-B", "--brightness", type=int, default=100, help="25, 50, 75, 100")
    p.add_argument("--ble", action="store_true", help="per Bluetooth statt USB senden")
    p.add_argument("--anim", nargs="+", metavar="DATEI",
                   help="Open-Source-Firmware: .anim-Dateien/Videos in den Animationsspeicher (per Bluetooth)")
    p.add_argument("--pin", help="Open-Source-Firmware mit SECURITY an: die PIN, die der Badge anzeigt")
    p.add_argument("--ble-timeout", type=int, default=30, help="Sekunden, die nach dem Badge gesucht wird")
    p.add_argument("-l", "--list-icons", action="store_true")
    a = p.parse_args()

    if a.list_icons:
        print(" ".join(":%s:" % k for k in SimpleTextAndIcons.bitmap_named))
        return
    if a.anim:
        sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "tools"))
        import anim_upload
        args = sys.argv[:1] + a.anim + (["--pin", a.pin] if a.pin else []) + \
            ["--ble-timeout", str(a.ble_timeout)]
        sys.argv = args
        return anim_upload.main()
    msgs = [text(m) for m in a.message] + [image_file(f) for f in a.image]
    if not msgs:
        p.error("mindestens eine Nachricht oder --image angeben")
    opts = dict(speed=_ints(a.speed), mode=_ints(a.mode), blink=_ints(a.blink),
                ants=_ints(a.ants), brightness=a.brightness)
    try:
        if a.ble:
            print("Suche Badge per Bluetooth (max. %ds) ..." % a.ble_timeout)
            BleBadge(timeout=a.ble_timeout, pin=a.pin).send(msgs, **opts)
        else:
            with Badge() as b:
                b.send(msgs, **opts)
    except RuntimeError as e:
        sys.exit("Fehler: %s" % e)
    print("OK: %d Nachricht(en) gesendet (%s)" % (len(msgs), "Bluetooth" if a.ble else "USB"))


if __name__ == "__main__":
    main()
