#!/usr/bin/env python3
"""Animationen per Bluetooth in den Animationsspeicher des Badges laden (Open-Source-Firmware).

Am Badge vorher BT-PAIRING wählen. Mehrere Dateien landen als Liste im Speicher. Am Badge
stehen sie unter ANIMATION einzeln mit Namen zur Wahl (Dateiname, höchstens 16 Zeichen) oder
als ALL nacheinander (KEY2 kurz = eine festhalten / nächste). Jeder Upload ersetzt den ganzen
Inhalt. Bricht die Verbindung ab, einfach denselben Befehl noch mal starten:
der Upload läuft dort weiter, wo er aufgehört hat.

    .venv/bin/python tools/anim_upload.py examples/anim/badapple_stretch.anim
    .venv/bin/python tools/anim_upload.py clip.mp4 zweites.anim:3
    .venv/bin/python tools/anim_upload.py clip.mp4 --fit crop --every 2
    .venv/bin/python tools/anim_upload.py a.anim b.anim --bundle-out paket.bndl
    .venv/bin/python tools/anim_upload.py logo.anim --target boot
    .venv/bin/python tools/anim_upload.py --clear charge

--target boot/charge: eigenes Start- bzw. Ladebild (je 8 KB, eine Animation). Das Startbild läuft beim
Einschalten einmal durch, das Ladebild in Schleife neben der Akkuanzeige (nur Spalten 16–43 sichtbar).
--clear boot/charge stellt das Standardbild wieder her.

Eingaben: .anim-Dateien (tools/anim_codec.py) oder Videos/GIFs (werden hier umgewandelt).
„datei:3“ = diesen Eintrag 3-mal abspielen, bevor der nächste kommt.
Ist am Badge SECURITY an, die angezeigte PIN mit --pin angeben.

Paketformat und Protokoll: firmware/src/store.h und firmware/src/ble/profile/upload.c.
"""
import argparse
import asyncio
import struct
import sys
import time
import unicodedata
import zlib
from pathlib import Path

SERVICE_ADV = "0000fee0-0000-1000-8000-00805f9b34fb"  # wirbt das Badge immer mit
LEGACY_CHAR = "0000fee1-0000-1000-8000-00805f9b34fb"  # PIN geht hierhin
UPLOAD_CHAR = "0000f071-0000-1000-8000-00805f9b34fb"
CAPACITY = 0x3C000 - 256          # Animationen (STORE_CAP)
SPRITE_CAPACITY = 0x2000 - 256    # Start- und Ladebild (SPRITE_CAP)
TARGETS = {"anim": 0, "boot": 1, "charge": 2}
TARGET_NAMES = {0: "Animationen", 1: "Startbild", 2: "Ladebild"}
MAX_ITEMS = 32
NAME_LEN = 16                     # STORE_NAME_LEN
BUNDLE_HEAD = struct.Struct("<4sHH")
ITEM = struct.Struct("<IIHH")
ANIM_HEAD = struct.Struct("<4sHHII")
STATUS = struct.Struct("<4B4I2HBBI")
STATUS_FIELDS = ("proto", "state", "err", "busy", "received", "total", "capacity", "crc",
                 "mtu", "interval", "last", "target", "stored")
STATES = {0: "bereit", 1: "empfängt", 2: "prüft", 3: "fertig", 4: "Fehler"}
ERRORS = {0: "ok", 1: "zu groß", 2: "Flash-Fehler", 3: "CRC falsch", 4: "Inhaltsverzeichnis ungültig",
          5: "Badge beschäftigt (wandelt gerade alte Daten um)",
          6: "Badge verlangt die PIN (SECURITY an): die 4-stellige Zahl vom Badge angeben",
          7: "Befehl passt nicht zum Zustand"}
ST_RX, ST_VERIFY, ST_DONE, ST_ERROR = 1, 2, 3, 4


def capacity(target):
    return CAPACITY if target == TARGETS["anim"] else SPRITE_CAPACITY


def anim_info(data):
    magic, version, hsize, frames, frame_us = ANIM_HEAD.unpack_from(data)
    if magic != b"ANIM" or version != 1:
        raise ValueError("keine ANIM-v1-Datei")
    return frames, frame_us


_UMLAUTS = str.maketrans({"ä": "ae", "ö": "oe", "ü": "ue", "Ä": "Ae", "Ö": "Oe", "Ü": "Ue", "ß": "ss"})


def badge_name(name):
    """Name so, wie ihn die Schrift des Badges kann: ASCII 32-126, höchstens NAME_LEN Zeichen."""
    s = unicodedata.normalize("NFKD", str(name).translate(_UMLAUTS))
    s = "".join(c for c in s if not unicodedata.combining(c))
    s = "".join(c if " " <= c <= "~" else "?" for c in " ".join(s.split()))
    return s[:NAME_LEN].rstrip()


def build_bundle(items):
    """items: Liste von (anim_bytes, wiederholungen[, name]) -> Paket mit Inhaltsverzeichnis
    (Version 2, mit Namen; die Firmware braucht dafür Patch 41)."""
    if not 1 <= len(items) <= MAX_ITEMS:
        raise ValueError("1 bis %d Einträge erlaubt" % MAX_ITEMS)
    head = [BUNDLE_HEAD.pack(b"BNDL", 2, len(items))]
    names = []
    body = bytearray()
    base = BUNDLE_HEAD.size + (ITEM.size + NAME_LEN) * len(items)  # immer durch 4 teilbar
    for data, repeat, *name in items:
        anim_info(data)
        body += b"\xff" * (-len(body) % 4)  # Einträge auf 4 B ausrichten
        head.append(ITEM.pack(base + len(body), len(data), repeat, 0))
        names.append(badge_name(name[0] if name else "").encode().ljust(NAME_LEN, b"\0"))
        body += data
    return b"".join(head + names) + bytes(body)


def load_item(spec, a):
    path, _, rep = spec.partition(":")
    if rep and not rep.isdigit():  # Doppelpunkt im Dateinamen
        path, rep = spec, ""
    repeat = int(rep) if rep else 1
    p = Path(path).expanduser()
    if p.suffix.lower() == ".anim":
        data = p.read_bytes()
    else:
        sys.path.insert(0, str(Path(__file__).resolve().parent))
        from anim_codec import encode, decode, load_frames
        frames = load_frames(str(p), a.fit, 0.5, a.threshold, a.invert)[::a.every]
        data = encode(frames, round(1e6 * a.every / a.fps))
        if decode(data)[1] != frames:
            sys.exit("Fehler: Decoder-Probe für %s fehlgeschlagen" % p)
    frames, frame_us = anim_info(data)
    print("  %-40s %6d Frames à %5.1f ms (%6.1f s), %7d B, %d×"
          % (p.name, frames, frame_us / 1000, frames * frame_us / 1e6, len(data), repeat))
    return data, repeat, p.stem


def status(raw):
    # ältere Firmware liefert weniger Felder (z. B. ohne target): mit 0 auffüllen
    return dict(zip(STATUS_FIELDS, STATUS.unpack(bytes(raw[:STATUS.size]).ljust(STATUS.size, b"\0"))))


async def find_badge(timeout):
    from bleak import BleakScanner
    return await BleakScanner.find_device_by_filter(
        lambda d, adv: SERVICE_ADV in [u.lower() for u in adv.service_uuids], timeout=timeout)


class UploadError(Exception):
    pass


def pin_packet(pin):
    """PIN fürs Badge (SECURITY an): 4 Ziffern, als 16-B-Paket an FEE1 (wie die Hersteller-App)."""
    pin = str(pin).strip()
    if len(pin) != 4 or not pin.isdigit():
        raise UploadError("PIN muss 4 Ziffern haben (steht am Badge nach BT-PAIRING)")
    return pin.encode().ljust(16, b"\0")


def frames_to_anim(frames, frame_us):
    """frames: Liste von 44x11-Bildern (PIL, 1 Bit oder Graustufen, hell = an) -> ANIM v1."""
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    from anim_codec import encode
    cols = []
    for img in frames:
        g = img.convert("L").load()
        cols.append(tuple(sum(1 << y for y in range(11) if g[x, y] >= 128) for x in range(44)))
    return encode(cols, int(round(frame_us)))


async def _connect_char(client, pin):
    char = client.services.get_characteristic(UPLOAD_CHAR)
    if char is None:
        raise UploadError("Badge hat den Upload-Dienst 0xF071 nicht – läuft die Open-Source-Firmware?")
    if pin:
        pkt = pin_packet(pin)
        try:
            await client.write_gatt_char(LEGACY_CHAR, pkt, response=True)
        except Exception:  # falsche PIN: Badge antwortet mit Fehler
            raise UploadError("PIN falsch – bitte die Zahl verwenden, die der Badge gerade anzeigt")
    return char


async def upload_once(dev, data, crc, pin, log, progress, target=0, check=None):
    """Ein Verbindungsversuch. True = fertig. check(status) läuft vor dem Beginn (der den
    alten Inhalt ungültig macht) und kann per Ausnahme abbrechen."""
    from bleak import BleakClient
    async with BleakClient(dev) as client:
        char = await _connect_char(client, pin)
        st = status(await client.read_gatt_char(char))
        if check:
            check(st)
        if target == TARGETS["anim"] and st["stored"] == crc:
            log("Badge hat genau diesen Inhalt schon.")
            return True
        try:
            await client.write_gatt_char(char, struct.pack("<BIIBB", 1, len(data), crc, 1, target), response=True)
        except Exception as e:
            st = status(await client.read_gatt_char(char))
            if st["last"]:
                raise UploadError("Badge lehnt den Upload ab: %s" % ERRORS.get(st["last"], st["last"]))
            raise UploadError("Badge lehnt den Upload ab: %s" % e)
        st = status(await client.read_gatt_char(char))
        if st["last"]:
            raise UploadError("Badge lehnt den Upload ab: %s" % ERRORS.get(st["last"], st["last"]))
        if st["target"] != target:
            # alte Firmware kennt kein Ziel und hätte in die Animationen geschrieben
            raise UploadError("Die Firmware auf dem Badge kennt Start-/Ladebild noch nicht – bitte aktualisieren")
        if st["state"] == ST_DONE and st["crc"] == crc and st["total"] == len(data):
            log("Badge hat genau diesen Inhalt schon.")
            return True
        await asyncio.sleep(1.5)  # Zeit für das schnellere Verbindungsintervall
        st = status(await client.read_gatt_char(char))
        chunk = char.max_write_without_response_size - 5
        off = st["received"]
        log("Verbunden: MTU %d, Intervall %.2f ms, %d B je Paket%s"
              % (st["mtu"], st["interval"] * 1.25, chunk,
                 ", setze fort bei %.1f KB" % (off / 1024) if off else ""))

        # bleak hat für Writes ohne Antwort keine Flusskontrolle: Ist die Warteschlange von
        # CoreBluetooth voll, verwirft macOS Pakete stillschweigend. Deshalb selbst warten.
        periph = getattr(getattr(client, "_backend", None), "_peripheral", None)

        sent = 0

        async def ready():
            if periph is not None:
                while not periph.canSendWriteWithoutResponse():
                    await asyncio.sleep(0.001)
            elif sent and sent % 64 == 0:
                # Ohne CoreBluetooth (z. B. Linux/BlueZ) gibt es diese Abfrage nicht. Ersatz: ab und zu lesen,
                # die Antwort kommt erst nach allen Writes davor. So stauen sich nie mehr als 64 Pakete auf
                await client.read_gatt_char(char)

        t0 = time.perf_counter()
        start, last, gaps = off, t0, 0
        while off < len(data):
            for off in range(off, len(data), chunk):
                await ready()
                await client.write_gatt_char(
                    char, bytes([2]) + struct.pack("<I", off) + data[off:off + chunk], response=False)
                sent += 1
                now = time.perf_counter()
                if now - last > 0.5:
                    last = now
                    done = min(off + chunk, len(data))
                    progress(done, len(data), (done - start) / 1024 / (now - t0))
            # Lesen kommt erst nach allen Writes davor an, zeigt also den echten Stand
            st = status(await client.read_gatt_char(char))
            if st["state"] == ST_ERROR:
                raise UploadError("Badge meldet Fehler: %s" % ERRORS.get(st["err"], st["err"]))
            off = st["received"]
            if off < len(data):
                gaps += 1
                log("  Lücke: Badge hat %d B, sende ab dort neu" % off)
                if gaps > 20:
                    raise UploadError("Zu viele Lücken, Abbruch")
        progress(len(data), len(data), 0)
        secs = time.perf_counter() - t0
        log("Übertragen: %.1f KB in %.1f s (%.1f KB/s)" % ((len(data) - start) / 1024, secs,
                                                              (len(data) - start) / 1024 / max(secs, 1e-3)))

        await client.write_gatt_char(char, bytes([3]), response=True)
        for _ in range(100):  # CRC-Prüfung läuft am Badge im Hintergrund
            st = status(await client.read_gatt_char(char))
            if st["state"] in (ST_DONE, ST_ERROR):
                break
            await asyncio.sleep(0.1)
        if st["state"] != ST_DONE:
            raise UploadError("Badge meldet: %s (%s)" % (STATES.get(st["state"], st["state"]),
                                                          ERRORS.get(st["err"], st["err"])))
        return True


def _print_progress(done, total, kbs):
    if done < total:
        print("  %6.1f / %.1f KB  %5.1f KB/s" % (done / 1024, total / 1024, kbs), flush=True)


async def upload_async(data, pin=None, retries=5, timeout=30, log=print, progress=_print_progress, target=0,
                       check=None):
    crc = zlib.crc32(data)
    for attempt in range(1, retries + 1):
        log("Suche Badge …")
        dev = await find_badge(timeout)
        if not dev:
            raise UploadError("Kein Badge gefunden – am Badge BT-PAIRING gewählt?")
        try:
            if await upload_once(dev, data, crc, pin, log, progress, target, check):
                log("FERTIG: Speicher gültig, CRC %08X. %s" % (crc, {
                    0: "Am Badge ANIMATION wählen.",
                    1: "Erscheint beim nächsten Einschalten.",
                    2: "Erscheint, wenn der Badge am USB eingeschaltet wird."}[target]))
                return
        except UploadError:
            raise
        except Exception as e:  # Verbindung weg: neu verbinden, Badge setzt fort
            log("Verbindung abgebrochen (%s), Versuch %d/%d …" % (e, attempt, retries))
            await asyncio.sleep(1)
    raise UploadError("Upload nicht abgeschlossen. Noch mal starten, er setzt fort.")


async def read_status(timeout=30):
    from bleak import BleakClient
    dev = await find_badge(timeout)
    if not dev:
        raise UploadError("Kein Badge gefunden – am Badge BT-PAIRING gewählt?")
    async with BleakClient(dev) as client:
        return status(await client.read_gatt_char(UPLOAD_CHAR))


def upload(data, **kw):
    """Paket (build_bundle) per BLE hochladen, mit Fortsetzen bei Abbruch. target: TARGETS"""
    asyncio.run(upload_async(data, **kw))


async def clear_async(target, pin=None, timeout=30):
    from bleak import BleakClient
    dev = await find_badge(timeout)
    if not dev:
        raise UploadError("Kein Badge gefunden – am Badge BT-PAIRING gewählt?")
    async with BleakClient(dev) as client:
        char = await _connect_char(client, pin)
        try:
            await client.write_gatt_char(char, bytes([4, target]), response=True)
        except Exception as e:
            raise UploadError("Badge kennt das Zurücksetzen nicht (Firmware zu alt?): %s" % e)
        st = status(await client.read_gatt_char(char))
        if st["last"]:
            raise UploadError("Badge lehnt ab: %s" % ERRORS.get(st["last"], st["last"]))


def clear(target, **kw):
    """Start- oder Ladebild entfernen, der Badge zeigt wieder das Standardbild."""
    asyncio.run(clear_async(target, **kw))


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("files", nargs="*", help=".anim oder Video, optional :N für N Wiederholungen")
    p.add_argument("--status", action="store_true", help="nur den Zustand des Badges anzeigen")
    p.add_argument("--bundle-out", help="Paket nur in diese Datei schreiben, nicht senden")
    p.add_argument("--target", choices=TARGETS, default="anim",
                   help="anim = Animationen (Standard), boot = Startbild, charge = Ladebild")
    p.add_argument("--clear", choices=("boot", "charge"), help="Start-/Ladebild auf Standard zurücksetzen")
    p.add_argument("--pin", help="PIN vom Badge, wenn SECURITY an ist")
    p.add_argument("--retries", type=int, default=5, help="Neu verbinden bei Abbruch (Standard 5)")
    p.add_argument("--ble-timeout", type=int, default=30)
    g = p.add_argument_group("Videos umwandeln")
    g.add_argument("--fit", choices=("crop", "letterbox", "stretch"), default="stretch")
    g.add_argument("--threshold", type=int, default=128)
    g.add_argument("--invert", action="store_true")
    g.add_argument("--every", type=int, default=1, help="nur jedes N-te Bild")
    g.add_argument("--fps", type=float, default=30.0, help="Bildrate des Quellvideos")
    a = p.parse_args()

    if a.status:
        try:
            st = asyncio.run(read_status(a.ble_timeout))
        except UploadError as e:
            sys.exit(str(e))
        print("Zustand %s, Fehler: %s, %d/%d B, Kapazität %d B, MTU %d, Intervall %.2f ms, %s%s"
              % (STATES.get(st["state"], st["state"]), ERRORS.get(st["err"], st["err"]), st["received"],
                 st["total"], st["capacity"], st["mtu"], st["interval"] * 1.25,
                 "Speicher CRC %08X" % st["stored"] if st["stored"] else "Speicher leer",
                 ", wandelt gerade um" if st["busy"] else ""))
        return
    if a.clear:
        try:
            clear(TARGETS[a.clear], pin=a.pin, timeout=a.ble_timeout)
        except UploadError as e:
            sys.exit(str(e))
        print("%s zurückgesetzt." % TARGET_NAMES[TARGETS[a.clear]])
        return
    if not a.files:
        p.error("mindestens eine Datei angeben")
    target = TARGETS[a.target]
    if target and len(a.files) != 1:
        p.error("Start-/Ladebild: genau eine Datei")
    print("Einträge:")
    bundle = build_bundle([load_item(f, a) for f in a.files])
    cap = capacity(target)
    print("Paket: %d B von %d B (%.0f %%), CRC32 %08X"
          % (len(bundle), cap, 100 * len(bundle) / cap, zlib.crc32(bundle)))
    if len(bundle) > cap:
        sys.exit("Zu groß für den Speicher des Badges")
    if a.bundle_out:
        Path(a.bundle_out).write_bytes(bundle)
        print("Geschrieben: %s" % a.bundle_out)
        return
    try:
        upload(bundle, pin=a.pin, retries=a.retries, timeout=a.ble_timeout, target=target)
    except UploadError as e:
        sys.exit(str(e))


if __name__ == "__main__":
    main()
