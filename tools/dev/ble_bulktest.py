#!/usr/bin/env python3
"""BLE-Durchsatztest fürs Badge (Gegenstück zu GAMES → BLETEST in der Test-Firmware).

Nur mit dem Test-Build der Firmware (-DFLASHTEST=1, überschreibt den Animationsspeicher).
Am Badge vorher GAMES → BLETEST wählen (KEY1 lang), es zeigt dann „BLE READY“.

    .venv/bin/python tools/dev/ble_bulktest.py              # 64 KB, in den Flash
    .venv/bin/python tools/dev/ble_bulktest.py --kb 256 --fast
    .venv/bin/python tools/dev/ble_bulktest.py --no-write   # nur Empfang messen
    .venv/bin/python tools/dev/ble_bulktest.py --video clip.mp4 --fps 30
    .venv/bin/python tools/dev/ble_bulktest.py --fast --file anim/badapple_stretch.anim

Gesendet werden Frames im fb-Format der Firmware (44 Spalten × uint16 LE, Bit r = Zeile r,
88 B je Frame). Nach einem Lauf mit Flash spielt KEY1 lang am Badge sie ab.
"""
import argparse
import asyncio
import math
import struct
import sys
import time
import zlib
from pathlib import Path

from bleak import BleakClient, BleakScanner

SERVICE_ADV = "0000fee0-0000-1000-8000-00805f9b34fb"  # wirbt das Badge immer mit
BULK_CHAR = "0000f061-0000-1000-8000-00805f9b34fb"
W, H = 44, 11
FRAME_SIZE = W * 2
MAX_BYTES = 0x40000  # 0x30000-0x6FFFF
PHY = {1: "1M", 2: "2M", 3: "Coded"}
STATS = struct.Struct("<7I2H4B")
STATS_FIELDS = ("bytes", "packets", "errors", "ms", "rx_crc", "flash_crc", "flash_ret",
                "mtu", "interval", "done", "init_status", "phy", "dle_ret")


def frame_bytes(pixels):
    """pixels(x, y) -> bool  ->  88 B im fb-Format."""
    cols = [sum(1 << y for y in range(H) if pixels(x, y)) for x in range(W)]
    return struct.pack("<%dH" % W, *cols)


def synthetic_frames(n):
    """Laufende Sinuswelle plus springender Ball, damit Ruckler auffallen."""
    out = []
    for k in range(n):
        bx = k % (2 * (W - 2))
        bx = bx if bx < W - 1 else 2 * (W - 2) - bx
        by = int(abs(math.sin(k * 0.15)) * (H - 2))

        def px(x, y):
            wave = int(round(5 + 4 * math.sin((x + k) * 0.35)))
            return y == wave or (abs(x - bx) <= 1 and abs(y - (H - 2 - by)) <= 1)
        out.append(frame_bytes(px))
    return out


def video_frames(path, fps, n, threshold, invert):
    sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "legacy"))
    from video import read_frames  # noqa: E402  (legacy/video.py: tastet mit fester Bildrate ab)
    imgs = read_frames(path, 0, n / fps + 1, fps, "stretch", 0.5)[:n]
    out = []
    for img in imgs:
        g = img.load()
        out.append(frame_bytes(lambda x, y: (g[x, y] >= threshold) != invert))
    return out


def stats(raw):
    return dict(zip(STATS_FIELDS, STATS.unpack(bytes(raw[:STATS.size]))))


async def run(a):
    if a.file:
        data = Path(a.file).read_bytes()
        if len(data) > MAX_BYTES:
            sys.exit("Datei zu groß: %d B, Platz %d B" % (len(data), MAX_BYTES))
        print("Daten: %s, %d B, CRC32 %08X" % (a.file, len(data), zlib.crc32(data)))
    else:
        n_frames = a.kb * 1024 // FRAME_SIZE
        if a.video:
            frames = video_frames(a.video, a.fps, n_frames, a.threshold, a.invert)
        else:
            frames = synthetic_frames(n_frames)
        data = b"".join(frames)[:MAX_BYTES]
        print("Daten: %d Frames, %d B, CRC32 %08X" % (len(frames), len(data), zlib.crc32(data)))

    print("Suche Badge …")
    dev = await BleakScanner.find_device_by_filter(
        lambda d, adv: SERVICE_ADV in [u.lower() for u in adv.service_uuids], timeout=30)
    if not dev:
        sys.exit("Kein Badge gefunden – ist GAMES → BLETEST aktiv?")

    async with BleakClient(dev) as client:
        char = client.services.get_characteristic(BULK_CHAR)
        if char is None:
            sys.exit("Badge hat den Testdienst 0xF061 nicht – läuft die Test-Firmware?")
        st = stats(await client.read_gatt_char(char))
        if st["init_status"]:
            print("WARNUNG: BLE_LibInit meldet %d" % st["init_status"])

        flags = (0 if a.no_write else 1) | (2 if a.fast else 0) | (4 if a.phy2m else 0) | (8 if a.dle else 0)
        await client.write_gatt_char(char, bytes([1, flags]), response=True)
        if a.fast or a.phy2m or a.dle:
            await asyncio.sleep(2)  # Zeit für die Aktualisierung des Verbindungsintervalls

        st = stats(await client.read_gatt_char(char))
        chunk = (char.max_write_without_response_size if not a.response
                 else client.mtu_size - 3) - 5
        if a.chunk:
            chunk = min(chunk, a.chunk)
        print("Verbunden: MTU %d, Intervall %.2f ms, PHY %s, %d B Nutzdaten je Paket, %s"
              % (st["mtu"], st["interval"] * 1.25, PHY.get(st["phy"], "?"), chunk,
                 "mit Antwort" if a.response else "ohne Antwort"))

        # bleak hat für Writes ohne Antwort keine Flusskontrolle: Ist die Warteschlange von
        # CoreBluetooth voll, verwirft macOS Pakete stillschweigend. Deshalb selbst warten.
        periph = getattr(getattr(client, "_backend", None), "_peripheral", None)

        async def ready():
            if periph is not None and not a.response:
                while not periph.canSendWriteWithoutResponse():
                    await asyncio.sleep(0.001)

        t0 = time.perf_counter()
        last = t0
        off = 0
        resends = 0
        while off < len(data):
            for off in range(off, len(data), chunk):
                await ready()
                pkt = bytes([2]) + struct.pack("<I", off) + data[off:off + chunk]
                await client.write_gatt_char(char, pkt, response=a.response)
                now = time.perf_counter()
                if now - last > 1:
                    last = now
                    print("  %6.1f KB  %5.1f KB/s" % ((off + chunk) / 1024,
                                                      (off + chunk) / 1024 / (now - t0)), flush=True)
            # Lesen kommt erst nach allen Writes davor an, zeigt also den echten Stand
            got = stats(await client.read_gatt_char(char))["bytes"]
            off = len(data) if got >= len(data) else got
            if got < len(data):
                resends += 1
                print("  Lücke: Badge hat %d B, sende ab dort neu" % got)
                if resends > 20:
                    sys.exit("Zu viele Lücken, Abbruch")
        t1 = time.perf_counter()
        await client.write_gatt_char(char, bytes([3]), response=True)
        for _ in range(50):  # Abschluss läuft am Badge im eigenen Task
            st = stats(await client.read_gatt_char(char))
            if st["done"]:
                break
            await asyncio.sleep(0.1)

    crc = zlib.crc32(data)
    secs = t1 - t0
    print()
    print("Mac:   %d B in %.2f s = %.1f KB/s" % (len(data), secs, len(data) / 1024 / secs))
    if st["ms"]:
        print("Badge: %d B in %.2f s = %.1f KB/s (erstes bis letztes Paket)"
              % (st["bytes"], st["ms"] / 1000, st["bytes"] / 1024 / (st["ms"] / 1000)))
    print("Pakete %d, Fehler %d, Intervall %.2f ms, MTU %d, PHY %s%s"
          % (st["packets"], st["errors"], st["interval"] * 1.25, st["mtu"], PHY.get(st["phy"], "?"),
             "" if st["dle_ret"] == 0xFE else ", DLE-Anfrage %d" % st["dle_ret"]))
    print("CRC empfangen %s" % ("OK" if st["rx_crc"] == crc else "FALSCH %08X" % st["rx_crc"]))
    if not a.no_write:
        if st["flash_ret"]:
            print("Flash-Fehler %d" % st["flash_ret"])
        else:
            print("CRC Flash     %s" % ("OK" if st["flash_crc"] == crc else "FALSCH %08X" % st["flash_crc"]))
        if 256 * 1024 / (len(data) / secs) > 1:
            print("Hochgerechnet: 256 KB in ca. %.0f s" % (256 * 1024 / (len(data) / secs)))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--kb", type=int, default=64, help="Datenmenge in KB (max. 256)")
    p.add_argument("--no-write", action="store_true", help="Badge schreibt nicht in den Flash")
    p.add_argument("--fast", action="store_true", help="Verbindungsintervall 15 ms anfordern")
    p.add_argument("--2m", dest="phy2m", action="store_true", help="2M PHY anfordern")
    p.add_argument("--dle", action="store_true", help="Datenlängen-Erweiterung (251 B) anfordern")
    p.add_argument("--response", action="store_true", help="Writes mit Antwort (langsamer, zum Vergleich)")
    p.add_argument("--chunk", type=int, help="Nutzdaten je Paket begrenzen")
    p.add_argument("--video", help="Video statt Testmuster senden")
    p.add_argument("--file", help="fertige Datei senden, z. B. eine .anim aus tools/anim_codec.py")
    p.add_argument("--fps", type=float, default=30)
    p.add_argument("--threshold", type=int, default=128)
    p.add_argument("--invert", action="store_true")
    a = p.parse_args()
    a.kb = max(1, min(a.kb, 256))
    asyncio.run(run(a))


if __name__ == "__main__":
    main()
