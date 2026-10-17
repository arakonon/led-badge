#!/usr/bin/env python3
"""Diagnose: alten Upload (wie badge.py --ble) senden und jedes Paket mit Zeit protokollieren.
Danach (neu verbinden) den Status des Upload-Dienstes lesen (längster Hintergrundschritt)."""
import asyncio
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
sys.path.insert(0, str(Path(__file__).resolve().parent))
from badge import BLE_CHAR, build, text  # noqa: E402
from anim_upload import find_badge, status, UPLOAD_CHAR  # noqa: E402


async def main():
    from bleak import BleakClient
    buf = build([text("Zweiter Test"), text("OK")], mode=[1, 5], ants=[0, 1], speed=[6, 8])
    print("%d B = %d Pakete, echte Daten %d B" % (len(buf), len(buf) // 16,
          64 + 11 * sum((buf[16 + 2 * i] << 8) | buf[17 + 2 * i] for i in range(8))))
    dev = await find_badge(30)
    if not dev:
        sys.exit("kein Badge")
    t0 = time.perf_counter()
    disc = []
    async with BleakClient(dev, disconnected_callback=lambda c: disc.append(time.perf_counter() - t0)) as cl:
        print("verbunden nach %.2f s" % (time.perf_counter() - t0))
        for i in range(0, len(buf), 16):
            t = time.perf_counter()
            try:
                await cl.write_gatt_char(BLE_CHAR, buf[i:i + 16], response=True)
                print("  Paket %2d ok   %6.1f ms" % (i // 16, (time.perf_counter() - t) * 1000))
            except Exception as e:
                print("  Paket %2d FEHLER nach %6.1f ms: %s" % (i // 16, (time.perf_counter() - t) * 1000, e))
                break
        try:
            st = status(await cl.read_gatt_char(UPLOAD_CHAR))
            print("Status:", st, "längster Schritt %.1f ms" % (st["step_max"] * 0.625))
        except Exception as e:
            print("Status nicht lesbar:", e)
    print("Trennung bei", ["%.2f s" % d for d in disc])

asyncio.run(main())
