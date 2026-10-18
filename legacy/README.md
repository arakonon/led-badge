# Werkzeuge für die Hersteller-Firmware

Die Werkzeuge hier stammen aus der Zeit, als auf dem Badge noch die Original-Firmware lief: 8 Nachrichten
× 42 Bilder, feste Tempostufen, 48 px breite Animationsbilder. Gegen die Open-Source-Firmware laufen sie per
Bluetooth auch (über den alten Weg, der Badge wandelt beim Empfang um), nutzen aber ihren Speicher nicht aus.
Für neue Inhalte besser das Badge Studio im Hauptordner nehmen.

```sh
.venv/bin/python legacy/gui.py                     # altes Badge Studio (Port 8766), USB/BLE, Tempostufen
.venv/bin/python legacy/video.py clip.mp4          # Video → bis 336 Bilder (--preview = nur Vorschau)
.venv/bin/python legacy/pong.py                    # Endlos-Pong (336 Bilder, ca. 30 s Schleife)
.venv/bin/python legacy/pong.py --preview          # → legacy/pong_preview.gif
```

![Pong](pong_preview.gif)

## Protokoll (Hersteller-Firmware und alter Weg der Open-Source-Firmware)

64-Byte-Header: `"wang"`, Byte 5 Helligkeit (0x00/0x10/0x20/0x40 = 100/75/50/25 %), Byte 6 Blink-Bits,
Byte 7 Rahmen-Bits, Bytes 8–15 `(speed-1)<<4 | mode` pro Nachricht, Bytes 16–31 Länge je Nachricht
(2 Byte, big endian, in 8-Pixel-Spalten), Bytes 38–43 Datum/Uhrzeit. Danach die Bitmaps: je 8 Pixel breite
Spalte 11 Bytes (oben → unten, MSB = links), Nachrichten direkt hintereinander, auf 64 Byte aufgefüllt.

- USB: HID `0416:5020` („wch.cn / CH583“), 64-Byte-Reports (Report-ID 0 vorangestellt), 100 ms Pause je Block
- BLE: Service `FEE0`, 16-Byte-Writes mit Antwort auf `FEE1`, kein Koppeln nötig

Umgesetzt in `app/badge.py` (`build()`, `Badge`, `BleBadge`). Quelle: fossasia/led-name-badge-ls32.

## Gemessene Grenzen der Hersteller-Firmware

| Was | Ergebnis |
|---|---|
| Animationsbild | 48 px breit (6 Byte-Spalten), sichtbar die linken 44 |
| Länge je Animation | nur das untere Byte zählt → max. 255 Spalten = **42 Bilder je Nachricht** |
| Nachrichten | max. **8**, laufen nahtlos nacheinander |
| Speicher | 8 × 42 Bilder = 22,3 KB laufen sauber, mehr lässt das Protokoll nicht zu |
| USB-Tempo | 100 ms Pause je 64-Byte-Block nötig, mit 10 ms kam nur ca. 1 KB richtig an |

Tempo: Jedes Bild steht eine feste Zahl von Takten, **Takt ≈ 88,0 ms** (Modell trifft auf ≤ 2 %, Werte in
`SPEED_TICKS`/`TICK_S` in `app/badge.py`):

| Tempo | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
|---|---|---|---|---|---|---|---|---|
| Takte je Bild | 18 | 12 | 9 | 7 | 5 | 3 | 2 | 1 |
| Bilder/s | 0,63 | 0,95 | 1,26 | 1,62 | 2,27 | 3,79 | 5,68 | 11,4 |

## Fehlerbehebung (Hersteller-Firmware)

| Problem | Lösung |
|---|---|
| Badge aus, reagiert auf nichts, auch nicht per USB | Firmware hängt; der Akku ist fest verlötet, Abstecken hilft nicht. Gehäuse öffnen, Reset-Taster auf der Platine drücken |
| Nach USB-Übertragung nur die ersten Bilder ok, dann Rauschen | Übertragung zu schnell, die 100 ms je Block in `app/badge.py` nicht verkürzen |
| Rechner findet das Badge nicht per USB | Datenkabel statt Ladekabel, direkt am Rechner statt am Hub. Linux: udev-Regel aus `tools/linux/`. Test: `.venv/bin/python -c "import hid; print(hid.enumerate(0x0416, 0x5020))"` |
