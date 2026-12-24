# LED-Badge 11×44: Open-Source-Firmware und Badge Studio

Eigene Videos, GIFs, Bilder, Texte und gemalte Animationen per Bluetooth auf ein günstiges LED-Namensschild
(11 × 44 LEDs) bringen. Das Projekt besteht aus:

- **Firmware** (`firmware/`): [FOSSASIA badgemagic-firmware](https://github.com/fossasia/badgemagic-firmware)
  mit vielen Erweiterungen, darunter ein 240-KB-Animationsspeicher (Bad Apple komplett passt in 64 KB),
  eigenes Start-/Ladebild, Helligkeitsstufen, Game of Life und Fehlerkorrekturen
- **Badge Studio**: Weboberfläche im Browser zum Umwandeln und Senden
- **Kommandozeilen-Werkzeuge** und eine kleine Python-API

![Start- und Ladebild](docs/img/default_sprites.gif)

## Voraussetzungen

- **Badge mit Platine B1144C** (Chip WCH CH582M, USB-C, 2 Tasten), getestet mit `B1144C_260404` und
  `B1144C_250901`. Andere Varianten brauchen andere Build-Optionen, siehe `docs/firmware.md`
- **macOS** (getestet) oder **Linux** (vorbereitet, aber noch ungetestet, siehe [Linux](#linux)), jeweils mit
  Bluetooth. Zum Flashen ein USB-C-Kabel
- Python 3 (getestet mit 3.14), [ffmpeg](https://ffmpeg.org) für Videos (macOS: `brew install ffmpeg`)

## Einrichten

```sh
git clone https://github.com/arakonon/led-badge.git && cd led-badge
./setup.sh                    # Python-Umgebung .venv mit bleak, pillow, hidapi
```

## Firmware aufspielen (einmalig)

> **Achtung:** Die Original-Firmware des Herstellers ist auslesegeschützt und lässt sich **nicht sichern**. Nach
> dem Flashen ist sie weg, die Badge-Magic-App funktioniert aber weiter (siehe [Per Handy](#per-handy-badge-magic-app)).

Eine fertig gebaute Firmware liegt in `release/`, zum Flashen braucht es nur das Flash-Tool wchisp:

```sh
tools/setup_toolchain.sh --flash-only   # wchisp nach toolchain/ (ca. 2 MB)
tools/flash_firmware.sh                 # wartet auf den Bootloader und flasht release/badgemagic-b1144c.bin
```

Wer selbst bauen will (Compiler ca. 1,5 GB): `tools/setup_toolchain.sh`, dann `tools/build_firmware.sh`.
`flash_firmware.sh` nimmt danach automatisch den eigenen Build statt der Datei aus `release/`.

`flash_firmware.sh` wartet bis zu 5 Minuten darauf, dass sich das Badge im Bootloader meldet. Wie man es dort
hinbringt, hängt davon ab, was gerade darauf läuft.

### Erstes Flashen: der C3-Trick

Auf einem neuen Badge (Original-Firmware) oder wenn die Firmware hängt und keine Taste mehr reagiert, startet
der Bootloader nur nach einem echten Neustart. Den gibt es normalerweise nicht, weil der Akku fest verlötet ist:
Ab- und Anstecken reicht nicht, und der RESET-Taster auf der Platine startet nur die Firmware neu. Ausweg:

1. Gehäuse öffnen, Badge per USB an den Rechner stecken
2. `tools/flash_firmware.sh` starten
3. **KEY2 gedrückt halten**
4. Mit einer Metallpinzette **C3 kurz überbrücken**, also beide Kontakte des Bauteils gleichzeitig berühren.
   C3 ist das kleine Bauteil zwischen IC1 und dem RESET-Taster (Foto unten). Das erzwingt einen Neustart wie
   beim Einschalten
5. KEY2 erst loslassen, wenn das Skript „ISP-Bootloader erkannt“ meldet. Danach flasht es und endet mit
   „FERTIG“. Klappt es nicht, Schritte 3–5 wiederholen, solange das Skript noch wartet

Vorsicht: nur C3 überbrücken und mit der Pinzette keine anderen Bauteile berühren, der Akku ist angeschlossen.

![C3 auf der Platine, links neben dem RESET-Taster (Foto aus dem upstream-Projekt)](docs/img/c3_bootloader.jpg)

### Alle weiteren Male

Läuft schon diese Firmware, reicht **KEY2 ca. 3 s halten** (Badge am USB), bis ein einzelnes Pixel leuchtet.
Das geht im Menü und auch aus der Absturzanzeige.

## Bedienung am Badge

| Taste | Wirkung |
|---|---|
| KEY2 kurz / KEY1 kurz | im Menü hoch / runter (umstellbar unter SETTINGS → KEYS) |
| KEY1 lang (0,5 s) | auswählen |
| KEY2 lang (1 s) | zurück |
| KEY2 > 2 s | Bootloader (zum Flashen) |

Menü: **ANIMATION** (zeigt den Speicherinhalt. Bei mehreren Animationen erst eine Auswahl: ALL spielt alle
nacheinander, ein Name nur diese in Schleife; zu lange Namen laufen durch. Beim Abspielen KEY1 kurz = Pause,
KEY2 kurz = Eintrag festhalten bzw. nächster, KEY2 lang = zurück zur Auswahl), **BT-PAIRING** (Empfang per Bluetooth), **GAMES** (Life, Snake, Flappy, Pong), **STOPWATCH** (KEY1 kurz =
Start/Stopp, KEY2 kurz = auf 0), **SETTINGS**
(Helligkeit in 6 Stufen; Security: Uploads nur mit der angezeigten 4-stelligen PIN; Keys: die Taste kurz
drücken, die „hoch“ sein soll, je nach Badge liegt KEY1 oben oder unten; Source: Link zum Quellcode als
Lauftext), **OFF**.

## Inhalte senden

Vor jedem Senden am Badge **BT-PAIRING** wählen. USB geht mit dieser Firmware nicht (upstream-Fehler #152).

### Per Handy: Badge Magic App

Fürs Handy wird die offizielle App **Badge Magic** von FOSSASIA empfohlen (Android und iOS,
[fossasia/badgemagic-app](https://github.com/fossasia/badgemagic-app)). Texte, Icons, Zeichnungen und alle
Effekte funktionieren wie gewohnt: Das Badge empfängt sie auf dem alten Weg und wandelt sie danach in seinen
Animationsspeicher um (Anzeige „RX“ → „SAVE“ → „SAVED“). Wie jeder Upload ersetzt das den bisherigen Inhalt.
Für lange Videos, eigenes Start-/Ladebild und genaue Bildraten Badge Studio oder die Kommandozeile nehmen.

### Badge Studio

```sh
./studio                      # macOS auch per Doppelklick auf „Badge Studio.command“
```

Öffnet den Browser (`http://localhost:8765`). Oben die Quelle wählen:

- **Medien:** Video, GIF oder Bild aus „Downloads“ (oder Pfad eingeben). Ausschnitt/Strecken/Ganz,
  Helligkeitsschwelle, Invertieren, Dithering; bei Videos Start/Ende und Zeitmodus (Echtzeit, jedes N-te Bild,
  Zeitraffer)
- **Text:** Badge-Schrift mit Icons (`:heart:` usw.) und den 9 Effekten der Badge-Magic-App
- **Zeichnen:** Pixel-Editor 44 × 11 mit mehreren Bildern und Bilddauer

Rechts die Vorschau in echtem Tempo, das **Ziel** (*Animation*, *Startbild* beim Einschalten, *Ladebild* am USB)
mit Speicheranzeige und ggf. die **PIN**.

Beim Ziel *Animation* sammeln sich die Animationen in einer **Liste** (bis 32, zusammen 240 KB): mit Namen
(höchstens 16 Zeichen, so erscheinen sie im Menü des Badges), Wiederholungen für ALL, Reihenfolge,
**Ersetzen** (tauscht einen Eintrag gegen die aktuelle Animation) und Löschen. Die Liste bleibt gespeichert.
**Liste senden** ersetzt den ganzen Animationsspeicher durch sie. Liegt auf dem Badge etwas, das nicht aus
der Liste stammt (Handy-App, anderer Rechner), fragt Badge Studio vorher nach („Trotzdem ersetzen“).
Start- und Ladebild gehen direkt mit **Per Bluetooth senden**. Bricht ein Upload ab, einfach noch mal senden:
Er setzt fort.

### Kommandozeile

```sh
.venv/bin/python app/video.py clip.mp4                     # Video in Originalgeschwindigkeit
.venv/bin/python app/video.py clip.mp4 --start 1:05 -t 20  # Ausschnitt
.venv/bin/python app/video.py clip.mp4 --every 4 --timelapse --fit stretch
.venv/bin/python app/video.py clip.mp4 --preview           # nur Vorschau → video_preview.gif

./badge --anim examples/anim/badapple_stretch.anim clip.mp4:3   # mehrere Einträge (Name = Dateiname), :3 = 3× abspielen
./badge --ble ":heart: Hallo" -m 4                     # Text (Modi 0–8 wie in der App, -s Tempo 1–8)

.venv/bin/python tools/anim_upload.py logo.gif --target boot   # eigenes Startbild (--target charge = Ladebild)
.venv/bin/python tools/anim_upload.py --clear boot             # Standardbild wiederherstellen
.venv/bin/python tools/anim_upload.py --status                 # Zustand des Badges
```

Mit Security am Badge jeweils `--pin 1234` anhängen. Eigene Animationen in Python: `examples/eigener_code.py`.

## Linux

Getestet auf einem Rechner (Gentoo, x64): Einrichtung, Text per Bluetooth senden (`./badge --ble`), Firmware bauen
und flashen (KEY2-Weg). **Noch nicht ausprobiert:** Badge Studio, Videos, arm64 und das erste Flashen (C3-Trick).
Die Skripte erkennen das System selbst und laden die passenden Werkzeuge (x64 und arm64, z. B. Raspberry Pi mit
64-Bit-System).
Zusätzlich zu den Schritten oben:

- Pakete: `python3-venv` (falls kein [uv](https://docs.astral.sh/uv/)), `ffmpeg`, `bluez`
- USB-Rechte zum Flashen: `tools/setup_toolchain.sh` zeigt den Befehl, der `tools/linux/70-led-badge.rules`
  nach `/etc/udev/rules.d/` kopiert. Ohne die Regel meldet wchisp einen Zugriffsfehler
- Badge Studio mit `./studio` starten (`Badge Studio.command` ist nur für macOS). Die Dateiliste zeigt den
  Downloads-Ordner (per `xdg-user-dir`)

Rückmeldungen, ob es klappt, sind willkommen.

## Fehlerbehebung

| Problem | Lösung |
|---|---|
| „Kein Badge gefunden“ | Am Badge BT-PAIRING wählen, dann innerhalb von 30 s senden. Bluetooth am Rechner an? |
| „Badge lehnt ab“ | Security ist an: die PIN angeben, die das Badge gerade zeigt |
| Upload bricht ab | Denselben Befehl noch mal starten, er setzt an der Abbruchstelle fort |
| ANIMATION zeigt „NO DATA“ | Speicher leer oder letzter Upload unvollständig: erneut senden |
| Upload endet mit „Inhaltsverzeichnis ungültig“ | Firmware älter als Patch 41: Firmware aktualisieren, dann erneut senden |
| Badge hängt, KEY2 reagiert nicht | Bootloader per [C3-Trick](#erstes-flashen-der-c3-trick) starten und neu flashen |
| Anzeige „C … P …“ | Absturz der Firmware; KEY2 halten startet den Bootloader. Auflösen siehe `docs/firmware.md` |

## Aufbau des Repos

| Pfad | Inhalt |
|---|---|
| `studio`, `Badge Studio.command`, `badge` | Start von Badge Studio bzw. der Kommandozeile |
| `app/gui.py`, `app/gui/` | Badge Studio (Server + Weboberfläche) |
| `app/video.py` | Video/GIF → Animationsspeicher |
| `app/badge.py` | Texte per Bluetooth (alter Weg), Python-API, Weiterleitung `--anim` |
| `app/third_party/` | Schrift und Icons aus fossasia/led-name-badge-ls32 |
| `tools/anim_upload.py` | Upload in den Animationsspeicher (Paket bauen, BLE, Fortsetzen, Status) |
| `tools/anim_codec.py` | Animationsformat „ANIM v1“: Video → `.anim` |
| `tools/*_firmware.sh`, `tools/setup_toolchain.sh`, `tools/dump_eeprom.sh` | Firmware bauen und flashen, EEPROM lesen (gemeinsame Teile in `tools/lib.sh`) |
| `tools/linux/` | udev-Regel für die USB-Rechte unter Linux |
| `tools/make_default_sprites.py` | erzeugt das eingebaute Start-/Ladebild der Firmware |
| `tools/hosttest/` | Tests der Firmware-Logik auf dem Rechner (`run_store_sim.sh`) |
| `firmware/` | Firmware-Quellcode (Basis upstream `b2137f0` + eigene Patches) |
| `release/` | fertig gebaute Firmware für B1144C mit Prüfsumme |
| `examples/` | Beispiel für eigenen Python-Code, `examples/anim/` Beispiel-Animationen |
| `legacy/` | Werkzeuge und Protokoll der Hersteller-Firmware |
| `docs/firmware.md` | Firmware-Technik: Speicheraufbau, Patch-Liste, Messwerte |

Nicht im Repo (per `.gitignore`): `.venv/`, `toolchain/`, `firmware/build/`, `.cache/` (Zwischenspeicher von
Badge Studio und seine Liste in `badge_list.json` und `list/`; ohne die Liste darf alles gelöscht werden), `media/` (eigene Quellvideos).

## Lizenzen

- Eigener Code: **GPL-2.0** (`LICENSE`)
- `firmware/`: **Apache-2.0** (`firmware/LICENSE.md`), © FOSSASIA und Mitwirkende. Die eigenen Änderungen
  und neuen Dateien darin stehen ebenfalls unter Apache-2.0; geänderte Dateien tragen einen Hinweis in der
  ersten Zeile, die Liste der Änderungen steht in `docs/firmware.md`
- `app/third_party/lednamebadge.py`: **GPL-2.0**, © fossasia/led-name-badge-ls32
