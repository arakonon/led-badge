# LED-Namensschild 11x44 (NB1144) vom Mac steuern

Eigene Inhalte (Texte, gemalte Bilder, Animationen, Videos) per Bluetooth aufs Badge. Seit 17.10.2026 läuft
auf dem Badge die Open-Source-Firmware mit eigenem Animationsspeicher (siehe unten); die Werkzeuge für die
Hersteller-Firmware liegen in `legacy/`.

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
| `video.py` | Video/GIF → Animationsspeicher (CLI) |
| `legacy/` | alte Werkzeuge für die Hersteller-Firmware: Badge Studio, `video.py`, `pong.py` (siehe unten) |
| `beispiel_eigener_code.py` | Minimalbeispiel für eigenen Code |
| `firmware/` | Open-Source-Firmware mit eigenen Patches (siehe unten und `HANDOFF_FIRMWARE.md`) |
| `tools/anim_upload.py` | Animationen in den Speicher der Open-Source-Firmware laden (BLE, mit Fortsetzen) |
| `tools/anim_codec.py` | Video → `.anim` (Format „ANIM v1“) |
| `tools/make_default_sprites.py` | eingebautes Start-/Ladebild der Firmware (Crewmate) → `firmware/src/res/default_sprites.c` |
| `tools/hosttest/` | Tests für Encoder und Animationsspeicher auf dem Mac |
| `anim/` | fertige `.anim`-Dateien (Bad Apple, Testball) |
| `upstream/` | fossasia/led-name-badge-ls32 (Schrift, Icons) |
| `.venv/` | Python-Umgebung (hidapi, bleak, pillow) |
| `.cache/` | von Badge Studio dekodierte Videos – kann jederzeit gelöscht werden |
| `vorschau/` | Vorschau-GIFs |

## Badge Studio (GUI)

**Doppelklick auf `Badge Studio.command`** (oder `~/led-badge/studio`) – der Browser öffnet sich automatisch.
Ein Alias der `.command`-Datei kann ins Dock oder auf den Schreibtisch. Läuft es schon, wird nur ein neuer Tab
geöffnet. Der Server beendet sich ~30 s nach dem Schließen des letzten Tabs selbst.

Oben wählt man die Quelle:

- **Medien:** Video, GIF oder Bild (PNG/JPG/WebP/BMP/TIFF) aus „Downloads“ wählen oder Pfad eingeben, *Laden*.
  Bei einem Bild entfallen Zeitleiste und Zeit-Einstellungen.
  - **Quelle:** bei *Ausschnitt* das Original mit Rahmen um den genutzten Streifen (ziehen = verschieben,
    Mausrad = Zoom); bei *Strecken* und *Ganz* das Bild im Badge-Format 4:1, so verzerrt bzw. verkleinert wie
    es auf dem Badge landet. LED-Raster darüber
  - **Zeitleiste:** Start/Ende-Griffe, Striche = übernommene Bilder, Hover zeigt das Bild
  - **Schwelle:** ab welcher Helligkeit eine LED leuchtet (256 Graustufen, angezeigt in %). Histogramm +
    Vergleichsleiste: aktuelles Bild bei 5 Schwellen, Klick übernimmt. Dazu Invertieren und Dithering
  - **Zeit:** *Echtzeit* (alle Bilder, Originalgeschwindigkeit), *Jedes N-te* (gleiche Länge, ruckeliger),
    *Zeitraffer* (jedes N-te Bild im Originaltakt = N× schneller)
- **Text:** Badge-Schrift mit Icons (`:heart:` usw., Liste unter dem Feld), Laufschrift ←/→ oder fest,
  Tempo in px/s, Invertieren
- **Zeichnen:** Pixel-Editor 44×11 (ziehen = malen, Rechtsklick/⌥ = radieren) mit mehreren Bildern und
  Bilddauer. *Vorheriges Bild zeigen* blendet das vorige Bild schwach ein; **„Neues Bild übernimmt das
  aktuelle“** (Standard an) kopiert bei *+ Bild* das aktuelle Bild, damit man weitermalen kann, statt neu
  anzufangen. Verschieben, Invertieren, Duplizieren; alles bleibt im Browser gespeichert

Rechts: **Badge-Vorschau** im echten Tempo (Leertaste = Play/Pause, Pfeiltasten = Einzelbild), **Ziel**
(*Animation* = Animationsspeicher, 240 KB; *Startbild* = läuft beim Einschalten einmal, Taste überspringt;
*Ladebild* = läuft beim Einschalten am USB neben der Akkuanzeige, nutzbar 28×11 rechts; je 8 KB),
Speicheranzeige in KB (exakt berechnet), Feld **PIN** (nur bei SECURITY am Badge) und **Per Bluetooth senden**.
Vorher am Badge BT-PAIRING wählen. Senden an *Animation* ersetzt den ganzen Animationsspeicher, Start- und
Ladebild bleiben davon unberührt. *Standard wiederherstellen* löscht das eigene Start- bzw. Ladebild.

## Texte und Bilder (CLI)

Mit der Open-Source-Firmware nur per Bluetooth (`--ble`, ggf. `--pin`); das Badge wandelt die Nachrichten
in seinen Animationsspeicher um. USB und `-B` galten für die Hersteller-Firmware.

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
.venv/bin/python video.py clip.mp4                           # ganzes Video in Originalgeschwindigkeit
.venv/bin/python video.py clip.mp4 --start 1:45 -t 20        # Ausschnitt
.venv/bin/python video.py clip.mp4 --every 2                 # jedes 2. Bild, gleiche Länge
.venv/bin/python video.py clip.mp4 --every 4 --timelapse     # jedes 4. Bild im Originaltakt = 4× schneller
```

Passt das Video nicht in die 240 KB, wird automatisch jedes N-te Bild genommen (N so klein wie möglich).

| Option | Bedeutung |
|---|---|
| `--fit crop` / `stretch` / `letterbox` | Streifen ausschneiden (Standard) / auf 44×11 strecken / ganzes Bild klein mittig |
| `--crop-y 0.3` | Höhe des Streifens (0 = oben, 0.5 = Mitte, 1 = unten) |
| `--threshold`, `--invert` | Helligkeitsschwelle 0..255, Schwarz/Weiß tauschen |
| `--pin 1234` | bei SECURITY am Badge |

Tipps: kontrastreiche Videos (Silhouetten, Strichgrafik) funktionieren am besten; bei 11 px Höhe wirken
gestreckte Bilder oft besser als abgeschnittene; Weiß-auf-Schwarz sieht auf LEDs meist besser aus.

## Legacy (Hersteller-Firmware)

Für die Original-Firmware (8 Nachrichten × 42 Bilder, feste Tempostufen, 48 px breite Bilder) liegen die alten
Werkzeuge unverändert in `legacy/`. Sie laufen gegen die Open-Source-Firmware zwar auch (über den alten Weg),
nutzen aber deren Speicher nicht aus.

```sh
~/led-badge/.venv/bin/python ~/led-badge/legacy/gui.py       # altes Badge Studio (Port 8766), USB/BLE, Tempostufen
~/led-badge/.venv/bin/python ~/led-badge/legacy/video.py clip.mp4 --realtime
~/led-badge/.venv/bin/python ~/led-badge/legacy/pong.py      # Endlos-Pong (336 Frames, ~30 s Schleife)
~/led-badge/.venv/bin/python ~/led-badge/legacy/pong.py --preview
```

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
`legacy/pong.py` (`messages(frames)`) verteilt eine Frame-Liste automatisch auf Nachrichten. `send(..., progress=cb)` meldet
den Fortschritt. Tempo-Modell: `badge.SPEED_FPS`.

## Ausprobierte Grenzen der Hersteller-Firmware (Stand 17.10.2026)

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
USB geht mit dieser Firmware im Normalbetrieb nicht (upstream #152), alles läuft per **Bluetooth**: am Badge
vorher **BT-PAIRING** wählen.

**Bedienung (2 Tasten):** KEY2 kurz = hoch, KEY1 kurz = runter (Build-Option `KEY_SWAP_UPDOWN`, ohne sie
umgekehrt), KEY1 lang = auswählen, KEY2 lang = zurück, KEY2 > 2 s = Bootloader (zum Flashen). In **ANIMATION**:
KEY1 kurz = Pause, KEY2 kurz = einen Eintrag festhalten bzw. zum nächsten (nach dem letzten wieder alle der
Reihe nach).

**GAMES:** SNAKE, FLAPPY, PONG und **LIFE** (Game of Life zum Zuschauen: läuft von selbst, bei Stillstand fällt
ein Zufallsfleck hinein, ab und zu ein neues Feld. KEY1 kurz = Pause, KEY2 kurz = neues Feld, KEY1 lang = Tempo
50/100/200/400 ms, KEY2 lang = Menü).

**SETTINGS:** *BRIGHTNESS* (6 Stufen 5 / 12 / 25 / 50 / 75 / 100 %, KEY1/KEY2 kurz = heller/dunkler, wirkt sofort, KEY1 lang = speichern,
KEY2 lang = verwerfen) und *SECURITY* (ENABLE = bei BT-PAIRING zeigt das Badge eine 4-stellige PIN, Uploads
gehen nur mit dieser PIN; schützt davor, dass jemand in Funkreichweite etwas aufspielt). PIN angeben: Badge Studio
Feld „PIN“, CLI `--pin 1234` (`badge --ble`, `badge --anim`, `tools/anim_upload.py`). Ohne PIN lehnt das Badge ab.
Einstellungen bleiben nach Aus/Ein erhalten.

### Animationsspeicher

Alles, was ANIMATION zeigt, liegt im freien Code-Flash (**240 KB ab 0x30000**, dahinter je 8 KB für das eigene
Start- und Ladebild) im Format „ANIM v1“
(`tools/anim_codec.py`, ca. 10 B je Bild bei Bad Apple). Er übersteht Ausschalten, den Bootloader und
Firmware-Updates (geprüft). Inhalt = Liste von bis zu 32 Animationen, jede mit eigener Bildrate und
Wiederholungszahl; jeder Upload ersetzt den ganzen Inhalt. Gültig wird ein Upload erst nach CRC-Prüfung,
ein abgebrochener Upload wird also nie halb angezeigt (dann steht „NO DATA“).

| Weg | Befehl | Was passiert |
|---|---|---|
| Neu: Animationen | `badge --anim film.mp4 clip.anim:3` oder `tools/anim_upload.py …` | Videos/GIFs/`.anim` als Liste, `:3` = 3× abspielen. **Fortsetzen nach Abbruch:** denselben Befehl noch mal starten |
| Neu: Video | `.venv/bin/python video.py clip.mp4` | ganzes Video in Originalgeschwindigkeit; passt es nicht, automatisch jedes N-te Bild. `--every N` (gleiche Länge, ruckeliger), `--every N --timelapse` (N× schneller), `--preview` |
| Neu: Start-/Ladebild | `tools/anim_upload.py logo.anim --target boot` bzw. `--target charge`, zurück mit `--clear boot` | Badge Studio: Ziel *Startbild*/*Ladebild* |
| Neu: GUI | Badge Studio: oben **Medien / Text / Zeichnen** | Medien: Video, GIF oder Bild. Video: Echtzeit / Jedes N-te / Zeitraffer. Text: Badge-Schrift mit Icons, Laufschrift ←/→ oder fest, Tempo in px/s. Zeichnen: Pixel-Editor 44×11 mit mehreren Bildern, Bilddauer, vorheriges Bild schwach sichtbar, „Neues Bild übernimmt das aktuelle“, Verschieben, Invertieren (bleibt im Browser gespeichert). Speicheranzeige in KB (exakt berechnet), „Per Bluetooth senden“ |
| Alt: Texte, Bilder | `badge --ble "Hallo" …`, Hersteller-App | Badge wandelt nach dem Empfang ins neue Format um (Anzeige „RX“ → „SAVE“ → „SAVED / BT OFF“). Alle Effekte wie vorher; kurze Nachrichten laufen in der Abfolge mindestens 3 s |
| Status | `tools/anim_upload.py --status` | Zustand des Badges (Upload, Fehler, Verbindung) |

Zahlen: Upload ca. 16–22 KB/s (240 KB in ca. 14 s), Bad Apple komplett (6572 Bilder, 3:39 min) = 64 KB.
Bei SECURITY an: `--pin` mit der am Badge angezeigten PIN.

Tempo des alten Wegs (Texte): Takt = 200 ms − 25 ms × (Tempo − 1); im Modus Animation steht jedes Bild
5 Takte (1000 … 125 ms). Bilder sind hier **44 px** breit (Hersteller-Firmware: 48), deshalb Videos besser
über den neuen Weg schicken.

Bauen und Flashen siehe `HANDOFF_FIRMWARE.md`. Die Toolchain (xPack GCC 15.2.0) und `wchisp` liegen lokal unter
`tools/`, sind aber nicht im Repository. Host-Tests (Encoder, Speicher mit simuliertem Flash):
`tools/hosttest/run_store_sim.sh`.

## Protokoll (kurz)

64-Byte-Header: `"wang"`, Byte 5 Helligkeit (0x00/0x10/0x20/0x40 = 100/75/50/25 %), Byte 6 Blink-Bits,
Byte 7 Rahmen-Bits, Bytes 8–15 `(speed-1)<<4 | mode` pro Nachricht, Bytes 16–31 Länge je Nachricht
(2 Byte, big endian, in 8-Pixel-Spalten), Bytes 38–43 Datum/Uhrzeit. Danach die Bitmaps: je 8 Pixel breite
Spalte 11 Bytes (oben→unten, MSB = links), Nachrichten direkt hintereinander, auf 64 Byte aufgefüllt.
USB: 64-Byte-HID-Reports (Report-ID 0 vorangestellt), BLE: 16-Byte-Writes auf `FEE1`.
Quelle: https://github.com/fossasia/led-name-badge-ls32 (liegt in `upstream/`).
