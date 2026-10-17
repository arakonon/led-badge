# LED-Namensschild 11x44 (NB1144) vom Mac steuern

Eigene Inhalte (Texte, Bilder, Animationen, Videos, Pong) per USB oder Bluetooth aufs Badge – ohne die
Firmware anzufassen. Die Handy-App funktioniert weiter (sie überschreibt aber, was vom Mac kam, und umgekehrt).

## Gerät

| | |
|---|---|
| Modell | „NB1144“ = **11 Zeilen × 44 Spalten** (App-Einstellung „11“). „NB1248“ wäre 12×48. Das sind Modellnamen, keine USB-IDs |
| Chip | **WCH CH582M** (Aufdruck auf der Platine, RISC-V mit BLE). Der USB-Name „CH583“ stammt nur aus der Original-Firmware |
| USB | HID-Gerät `0416:5020`, meldet sich als „wch.cn / CH583“, 64-Byte-Reports, kein Treiber nötig |
| Bluetooth | BLE ohne Gerätenamen, erkennbar am Service `FEE0`, Daten auf Characteristic `FEE1` (write + response). Nur sichtbar, solange am Badge per Knopf der Bluetooth-Empfang aktiv ist. Kein Koppeln in den macOS-Einstellungen nötig |
| Laden | Solange das Badge am Mac hängt, zeigt es nach einem Durchlauf den Ladebildschirm. Nach dem Abstecken läuft der Inhalt normal |
| Reset | **Reset-Knopf innen auf der Platine** (Gehäuse öffnen). Hilft, wenn das Badge hängt – siehe Fehlerbehebung |

## Fehlerbehebung

| Problem | Lösung |
|---|---|
| Badge plötzlich aus, reagiert auf keinen Knopf, Mac sieht es nicht per USB (auch mit vollem Akku) | Firmware hängt. Da der Akku fest angeschlossen ist, setzt An-/Abstecken den Chip **nicht** zurück. → Gehäuse öffnen, **Reset-Knopf innen drücken** (am 17.10.2026 so behoben) |
| Bildschirm schwarz nach Druck auf den Bluetooth-Knopf | trat nach einer fehlerhaften (zu schnellen) USB-Übertragung auf; An-/Abstecken bis zum Neustart, dann kurzen Text per USB senden |
| Nach einer USB-Übertragung nur die ersten Bilder ok, dann Rauschen | Übertragung zu schnell – `badge.py` wartet 100 ms je 64-Byte-Block, nicht verkürzen |
| Mac findet das Badge nicht per USB | Badge eingeschaltet? Datenkabel statt reinem Ladekabel? Direkt am Mac statt am Hub? `~/led-badge/.venv/bin/python -c "import hid; print(hid.enumerate(0x0416,0x5020))"` zeigt, ob es da ist |
| Bluetooth findet nichts | Bluetooth-Knopf am Badge drücken (Funk-Symbol muss erscheinen), dann innerhalb der Suchzeit senden |

## Dateien

| Datei | Zweck |
|---|---|
| `Badge Studio.command` / `studio` | Startet die GUI (Doppelklick im Finder bzw. Terminal) |
| `gui.py`, `gui/` | Badge Studio: Server + Weboberfläche |
| `badge` / `badge.py` | Texte/Bilder senden (CLI) + Python-API, Protokoll-Header, Tempo-Modell |
| `video.py` | Video/GIF → Animation (CLI) |
| `pong.py` | Endlos-Pong als Animation |
| `beispiel_eigener_code.py` | Minimalbeispiel für eigenen Code |
| `upstream/` | fossasia/led-name-badge-ls32 (Schrift, Icons) |
| `.venv/` | Python-Umgebung (hidapi, bleak, pillow) |
| `.cache/` | von Badge Studio dekodierte Videos – kann jederzeit gelöscht werden |
| `vorschau/` | Vorschau-GIFs |

## Badge Studio (GUI)

**Doppelklick auf `Badge Studio.command`** (oder `~/led-badge/studio`) – der Browser öffnet sich automatisch.
Ein Alias der `.command`-Datei kann ins Dock oder auf den Schreibtisch. Läuft es schon, wird nur ein neuer Tab
geöffnet. Der Server beendet sich ~30 s nach dem Schließen des letzten Tabs selbst.

- **Quelle:** bei *Ausschnitt* das Original mit Rahmen um den genutzten Streifen (ziehen = verschieben,
  Mausrad = Zoom); bei *Strecken* und *Ganz* das Bild im Badge-Format 4:1, so verzerrt bzw. verkleinert wie
  es auf dem Badge landet. LED-Raster darüber
- **Zeitleiste:** Start/Ende-Griffe, Striche = übernommene Bilder, gelb = abgeschnittener Rest, Hover zeigt das Bild
- **Badge-Vorschau:** läuft im gemessenen Badge-Tempo; Leertaste = Play/Pause, Pfeiltasten = Einzelbild
- **Schwelle:** ab welcher Helligkeit eine LED leuchtet (Video: 256 Graustufen 0 = schwarz … 255 = weiß,
  angezeigt in %). Histogramm + Vergleichsleiste: aktuelles Bild bei 5 Schwellen, Klick übernimmt.
  Dazu Invertieren und Dithering (Floyd-Steinberg) für Zwischentöne
- **Zeitmodi:**
  - *Echtzeit* – ganzer Bereich in Originallänge (wählt Tempo + jedes N-te Bild automatisch)
  - *Alles* – ganzer Bereich, möglichst flüssig (Zeitraffer)
  - *Jedes N-te* – nur jedes N-te Bild; Tempo „Automatisch“ wählt die Stufe, die der Originalgeschwindigkeit
    (Video-fps ÷ N) am nächsten kommt, der Hinweis zeigt die Abweichung. Bei 30 fps sind **N = 8** (Tempo 6)
    und **N = 24** (Tempo 3) praktisch Echtzeit
  - *Flüssig* – Abtastung im Badge-Takt, Bereich wird gekürzt
- **Senden** per USB oder Bluetooth mit Fortschritt – gesendet wird Bit für Bit, was die Vorschau zeigt

## Texte und Bilder (CLI)

```sh
~/led-badge/badge "Hallo Welt"                    # per USB
~/led-badge/badge --ble "Hallo Welt"              # per Bluetooth (vorher Knopf am Badge drücken)
~/led-badge/badge "Zeile 1" "Zeile 2" -m 0,4 -s 5 -B 50
~/led-badge/badge ":heart: Konrad" -a 1
~/led-badge/badge --image bild.png                # 11 px hoch
~/led-badge/badge -l                              # eingebaute Icons
```

| Option | Bedeutung |
|---|---|
| `-m` | Modus: 0 links, 1 rechts, 2 hoch, 3 runter, 4 fest, 5 Animation, 6 Snow, 7 Vorhang, 8 Laser |
| `-s` | Geschwindigkeit 1..8 |
| `-B` | Helligkeit 25/50/75/100 |
| `-b` | Blinken 0/1 |
| `-a` | Lauflicht-Rahmen 0/1 |
| `--ble` | per Bluetooth (`--ble-timeout` = Suchdauer in s) |

Bis zu 8 Nachrichten; Optionen kommagetrennt pro Nachricht. Umlaute werden unterstützt.

## Videos (CLI)

```sh
cd ~/led-badge
.venv/bin/python video.py clip.mp4 --preview                 # Vorschau → video_preview.gif, nichts senden
.venv/bin/python video.py clip.mp4                           # Tempo 8, so viel wie passt (~30 s)
.venv/bin/python video.py clip.mp4 --start 1:45 -t 20        # Ausschnitt
.venv/bin/python video.py clip.mp4 --realtime                # ganzes Video in Originallänge
.venv/bin/python video.py clip.mp4 --all                     # ganzes Video als Zeitraffer
.venv/bin/python video.py clip.mp4 --every 8                 # jedes 8. Bild
```

| Option | Bedeutung |
|---|---|
| `--fit crop` / `stretch` / `letterbox` | Streifen ausschneiden (Standard) / auf 44×11 strecken / ganzes Bild klein mittig |
| `--crop-y 0.3` | Höhe des Streifens (0 = oben, 0.5 = Mitte, 1 = unten) |
| `--threshold`, `--invert` | Helligkeitsschwelle 0..255, Schwarz/Weiß tauschen |
| `-s` | Tempo fest vorgeben |
| `--ble` | per Bluetooth senden |

Tipps: kontrastreiche Videos (Silhouetten, Strichgrafik) funktionieren am besten; bei 11 px Höhe wirken
gestreckte Bilder oft besser als abgeschnittene; Weiß-auf-Schwarz sieht auf LEDs meist besser aus.

## Pong

```sh
~/led-badge/.venv/bin/python ~/led-badge/pong.py             # Endlos-Pong (336 Frames, ~30 s Schleife)
~/led-badge/.venv/bin/python ~/led-badge/pong.py --seed 7    # andere Partie
~/led-badge/.venv/bin/python ~/led-badge/pong.py --preview   # Vorschau als GIF/PNG
```

Die Ballwechsel werden aus Trefferpunkten berechnet (zufällige Winkel, Bandenabpraller, steigendes Tempo); am
Ende verpasst der linke Schläger, kurze Pause, neuer Aufschlag = Frame 0 → nahtlose Endlosschleife ohne Mac.

## Eigener Code

```python
from badge import Badge, BleBadge, text, image
from PIL import Image, ImageDraw

img = Image.new("L", (44, 11)); ImageDraw.Draw(img).text((0, 0), "Hi", fill=255)
with Badge() as b:                                   # USB
    b.send([image(img), text("Hallo")], mode=["fixed", "left"], speed=5)
BleBadge().send([text("per Funk")], mode="fixed")     # Bluetooth
```

Animationen: Frames 48×11 nebeneinander in ein Bild, `mode="animation"`, je Nachricht max. 42 Frames –
`pong.messages(frames)` verteilt eine Frame-Liste automatisch auf Nachrichten. `send(..., progress=cb)` meldet
den Fortschritt. Tempo-Modell: `badge.SPEED_FPS`.

## Ausprobierte Grenzen dieser Firmware (Stand 17.10.2026)

| Was | Ergebnis |
|---|---|
| Animations-Frame | 48 px breit (6 Byte-Spalten), sichtbar die linken 44 |
| Länge je Animation | nur das untere Byte zählt → max. 255 Spalten = **42 Frames je Nachricht** (bei 82 Frames lief nur bis Frame 39, bei 60 bis 17) |
| Nachrichten | max. **8**, laufen nahtlos nacheinander; eine 9. Länge in den freien Header-Bytes 32–33 wird ignoriert |
| Speicher | 8 × 42 Frames = 22,3 KB laufen sauber (die 8-KB-Grenze aus upstream gilt hier nicht). Mehr lässt das Protokoll nicht zu |
| USB-Tempo | 100 ms Pause je 64-Byte-Block nötig; mit 10 ms kamen nur ~1 KB richtig an (Rest Rauschen) |
| Bluetooth-Modus | funktioniert auch mit 22-KB-Animation im Speicher. Schwarz wurde es nur nach einer fehlerhaften (zu schnellen) USB-Übertragung – An-/Abstecken bis zum Neustart hat geholfen |
| Text > 255 Spalten | nicht getestet (ob die Längenbegrenzung auch für Lauftext gilt, ist offen) |

### Animationstempo (gemessen)

Jedes Frame bleibt eine feste Zahl von Takten stehen, **Takt ≈ 88,0 ms** (aus allen 8 Messungen gefittet,
Modell trifft auf ≤ 2 %). Die Werte aus der upstream-Doku (1,2 … 15 B/s) stimmen für dieses Badge nicht.

| Tempo | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
|---|---|---|---|---|---|---|---|---|
| Takte je Frame | 18 | 12 | 9 | 7 | 5 | 3 | 2 | 1 |
| Bilder/s | 0,63 | 0,95 | 1,26 | 1,62 | 2,27 | 3,79 | 5,68 | 11,4 |
| Messung | 20 F in 31,84 s | 20 F in 21,12 s | 20 F in 15,81 s | 42 F in 25,75 s | 42 F in 18,54 s | 42 F in 10,98 s | 84 F in 14,83 s | 84 F in 7,25 s |

Neu messen: nummerierte Frames (`T<tempo> <nr>`) als je eine Nachricht pro Tempo senden und mit der
Stoppuhr von „Tx 01“ bis zum nächsten Abschnitt messen; Werte in `SPEED_TICKS`/`TICK_S` in `badge.py` eintragen.

## Open-Source-Firmware (seit 17.10.2026 auf dem Badge)

[fossasia/badgemagic-firmware](https://github.com/fossasia/badgemagic-firmware) läuft auf dem Badge (Platine
B1144C, CH582M), die Originalfirmware ist weg (war auslesegeschützt). Der Ordner `firmware/` enthält den Quellcode
auf Basis von upstream `b2137f0` plus eigene Patches (Liste, Messwerte und Arbeitsablauf in `HANDOFF_FIRMWARE.md`).
Wichtigste Neuerung: Animationen liegen im freien Code-Flash (256 KB ab 0x30000) im eigenen Format „ANIM v1“
(`tools/anim_codec.py`) und werden per BLE hochgeladen (`tools/ble_bulktest.py`). Bad Apple läuft damit komplett
(6572 Frames, 30 FPS, 64,7 KB). USB geht mit dieser Firmware im Normalbetrieb nicht (upstream #152), nur BLE.

Bauen und Flashen siehe `HANDOFF_FIRMWARE.md`. Die Toolchain (xPack GCC 15.2.0) und `wchisp` liegen lokal unter
`tools/`, sind aber nicht im Repository.

## Protokoll (kurz)

64-Byte-Header: `"wang"`, Byte 5 Helligkeit (0x00/0x10/0x20/0x40 = 100/75/50/25 %), Byte 6 Blink-Bits,
Byte 7 Rahmen-Bits, Bytes 8–15 `(speed-1)<<4 | mode` pro Nachricht, Bytes 16–31 Länge je Nachricht
(2 Byte, big endian, in 8-Pixel-Spalten), Bytes 38–43 Datum/Uhrzeit. Danach die Bitmaps: je 8 Pixel breite
Spalte 11 Bytes (oben→unten, MSB = links), Nachrichten direkt hintereinander, auf 64 Byte aufgefüllt.
USB: 64-Byte-HID-Reports (Report-ID 0 vorangestellt), BLE: 16-Byte-Writes auf `FEE1`.
Quelle: https://github.com/fossasia/led-name-badge-ls32 (liegt in `upstream/`).
