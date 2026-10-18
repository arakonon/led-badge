# LED-Badge 11×44: Open-Source-Firmware und Badge Studio

Eigene Videos, GIFs, Bilder, Texte und gemalte Animationen per Bluetooth auf ein günstiges LED-Namensschild
(11 × 44 LEDs) bringen. Das Projekt besteht aus:

- **Firmware** (`firmware/`): [FOSSASIA badgemagic-firmware](https://github.com/fossasia/badgemagic-firmware)
  mit vielen Erweiterungen, darunter ein 240-KB-Animationsspeicher (Bad Apple komplett passt in 64 KB),
  eigenes Start-/Ladebild, Helligkeitsstufen, Game of Life und Fehlerkorrekturen
- **Badge Studio**: Weboberfläche auf dem Mac zum Umwandeln und Senden
- **Kommandozeilen-Werkzeuge** und eine kleine Python-API

![Start- und Ladebild](docs/img/default_sprites.gif)

## Voraussetzungen

- **Badge mit Platine B1144C** (Chip WCH CH582M, USB-C, 2 Tasten). Andere Varianten brauchen andere
  Build-Optionen, siehe `docs/firmware.md`
- **macOS** mit Bluetooth (Flash-Skripte nutzen `ioreg`; Badge Studio und die Python-Werkzeuge laufen
  vermutlich auch anderswo, das ist aber ungetestet)
- Python 3 (getestet mit 3.14), [ffmpeg](https://ffmpeg.org) für Videos (`brew install ffmpeg`)

## Einrichten

```sh
git clone https://github.com/arakonon/led-badge.git && cd led-badge
./setup.sh                    # Python-Umgebung .venv mit bleak, pillow, hidapi
```

## Firmware aufspielen (einmalig)

> **Achtung:** Die Original-Firmware des Herstellers ist auslesegeschützt und lässt sich **nicht sichern**. Nach
> dem Flashen ist sie weg, die Hersteller-App funktioniert aber weiter (über den alten Weg).

```sh
tools/setup_toolchain.sh      # Compiler + Flash-Tool nach toolchain/ (ca. 1,5 GB)
tools/build_firmware.sh       # baut firmware/build/b1144c/badgemagic-ch582.bin
tools/flash_firmware.sh       # wartet auf den Bootloader und flasht
```

Zum Flashen das Badge per USB an den Mac stecken und **KEY2 ca. 3 s halten**, bis ein einzelnes Pixel
leuchtet. Bei der Original-Firmware (oder wenn nichts mehr reagiert) startet der Bootloader nur über einen
Trick mit geöffnetem Gehäuse, siehe [docs/firmware.md](docs/firmware.md#flashen).

## Bedienung am Badge

| Taste | Wirkung |
|---|---|
| KEY2 kurz / KEY1 kurz | im Menü hoch / runter |
| KEY1 lang (0,5 s) | auswählen |
| KEY2 lang (1 s) | zurück |
| KEY2 > 2 s | Bootloader (zum Flashen) |

Menü: **ANIMATION** (zeigt den Speicherinhalt; KEY1 kurz = Pause, KEY2 kurz = Eintrag festhalten bzw.
nächster), **BT-PAIRING** (Empfang per Bluetooth), **CLOCK MODE** (Uhr), **GAMES** (Life, Snake, Flappy, Pong), **SETTINGS**
(Helligkeit in 6 Stufen; Security: Uploads nur mit der angezeigten 4-stelligen PIN), **OFF**.

## Inhalte senden

Vor jedem Senden am Badge **BT-PAIRING** wählen. USB geht mit dieser Firmware nicht (upstream-Fehler #152).

### Badge Studio

```sh
./studio                      # oder Doppelklick auf „Badge Studio.command“
```

Öffnet den Browser (`http://localhost:8765`). Oben die Quelle wählen:

- **Medien:** Video, GIF oder Bild aus „Downloads“ (oder Pfad eingeben). Ausschnitt/Strecken/Ganz,
  Helligkeitsschwelle, Invertieren, Dithering; bei Videos Start/Ende und Zeitmodus (Echtzeit, jedes N-te Bild,
  Zeitraffer)
- **Text:** Badge-Schrift mit Icons (`:heart:` usw.) und den 9 Effekten der Hersteller-App
- **Zeichnen:** Pixel-Editor 44 × 11 mit mehreren Bildern und Bilddauer

Rechts die Vorschau in echtem Tempo, das **Ziel** (*Animation*, *Startbild* beim Einschalten, *Ladebild* am USB)
mit Speicheranzeige, ggf. die **PIN** und **Per Bluetooth senden**. Ein Upload ersetzt den ganzen
Animationsspeicher. Bricht er ab, einfach noch mal senden: Er setzt fort.

### Kommandozeile

```sh
.venv/bin/python video.py clip.mp4                     # Video in Originalgeschwindigkeit
.venv/bin/python video.py clip.mp4 --start 1:05 -t 20  # Ausschnitt
.venv/bin/python video.py clip.mp4 --every 4 --timelapse --fit stretch
.venv/bin/python video.py clip.mp4 --preview           # nur Vorschau → video_preview.gif

./badge --anim anim/badapple_stretch.anim clip.mp4:3   # mehrere Einträge, :3 = 3× abspielen
./badge --ble ":heart: Hallo" -m 4                     # Text (Modi 0–8 wie in der App, -s Tempo 1–8)

.venv/bin/python tools/anim_upload.py logo.gif --target boot   # eigenes Startbild (--target charge = Ladebild)
.venv/bin/python tools/anim_upload.py --clear boot             # Standardbild wiederherstellen
.venv/bin/python tools/anim_upload.py --status                 # Zustand des Badges
```

Mit Security am Badge jeweils `--pin 1234` anhängen. Eigene Animationen in Python: `examples/eigener_code.py`.

## Fehlerbehebung

| Problem | Lösung |
|---|---|
| „Kein Badge gefunden“ | Am Badge BT-PAIRING wählen, dann innerhalb von 30 s senden. Bluetooth am Mac an? |
| „Badge lehnt ab“ | Security ist an: die PIN angeben, die das Badge gerade zeigt |
| Upload bricht ab | Denselben Befehl noch mal starten, er setzt an der Abbruchstelle fort |
| ANIMATION zeigt „NO DATA“ | Speicher leer oder letzter Upload unvollständig: erneut senden |
| Badge hängt, KEY2 reagiert nicht | Bootloader per C3-Trick starten und neu flashen, siehe `docs/firmware.md` |
| Anzeige „C … P …“ | Absturz der Firmware; KEY2 halten startet den Bootloader. Auflösen siehe `docs/firmware.md` |

## Aufbau des Repos

| Pfad | Inhalt |
|---|---|
| `gui.py`, `gui/`, `studio`, `Badge Studio.command` | Badge Studio (Server + Weboberfläche) |
| `video.py` | Video/GIF → Animationsspeicher |
| `badge.py`, `badge` | Texte per Bluetooth (alter Weg), Python-API, Weiterleitung `--anim` |
| `tools/anim_upload.py` | Upload in den Animationsspeicher (Paket bauen, BLE, Fortsetzen, Status) |
| `tools/anim_codec.py` | Animationsformat „ANIM v1“: Video → `.anim` |
| `tools/*_firmware.sh`, `tools/setup_toolchain.sh`, `tools/dump_eeprom.sh` | Firmware bauen und flashen, EEPROM lesen |
| `tools/make_default_sprites.py` | erzeugt das eingebaute Start-/Ladebild der Firmware |
| `tools/hosttest/` | Tests der Firmware-Logik auf dem Mac (`run_store_sim.sh`) |
| `tools/dev/` | Messwerkzeuge aus der Entwicklung (Kompressionsvergleich, BLE-Durchsatz, Diagnose) |
| `firmware/` | Firmware-Quellcode (Basis upstream `b2137f0` + eigene Patches) |
| `anim/` | Beispiel-Animationen |
| `examples/` | Beispiel für eigenen Python-Code |
| `legacy/` | Werkzeuge und Protokoll der Hersteller-Firmware |
| `docs/firmware.md` | Firmware-Technik: Speicheraufbau, Patch-Liste, Messwerte |
| `third_party/` | Schrift und Icons aus fossasia/led-name-badge-ls32 |

Nicht im Repo (per `.gitignore`): `.venv/`, `toolchain/`, `firmware/build/`, `.cache/` (Zwischenspeicher von
Badge Studio, darf jederzeit gelöscht werden), `media/` (eigene Quellvideos).

## Lizenzen

- Eigener Code: **GPL-2.0** (`LICENSE`)
- `firmware/`: **Apache-2.0** (`firmware/LICENSE.md`), © FOSSASIA und Mitwirkende, mit eigenen Änderungen
  (Liste in `docs/firmware.md`)
- `third_party/lednamebadge.py`: **GPL-2.0**, © fossasia/led-name-badge-ls32
