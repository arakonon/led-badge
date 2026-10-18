# Hinweise für Claude

Nutzer spricht Deutsch. Commits ohne Claude als Co-Author. Committen/pushen nur auf Wunsch.
Technik, Patch-Liste und Erkenntnisse zur Firmware: `docs/firmware.md` (bei Firmware-Änderungen dort nachtragen,
neue Patches fortlaufend nummerieren). Bedienung: `README.md`.
Wird eine weitere upstream-Datei in `firmware/` geändert, bekommt sie in Zeile 1 den Hinweis
`/* Geaendert fuer led-badge, Liste der Aenderungen: docs/firmware.md */` (Apache-2.0 §4b, Zeilenenden erhalten),
neue Dateien `/* Neu fuer led-badge, Apache-2.0 wie die uebrige Firmware (siehe docs/firmware.md) */`.

## Stand (18.10.2026)

- Zwei Badges: Platine `B1144C_260404` (KEY1 gegen GND) und `B1144C_250901` (KEY1 gegen VCC). Auf beiden
  `firmware/build/b1144c/badgemagic-ch582.bin` (Standard-Build, ohne FLASHTEST), am Badge bestätigt inkl. KEYS
  und vieler Aus/An-Runden. Patches 1–42 (identisch mit `release/badgemagic-b1144c.bin`) bisher nur auf dem
  zuletzt angesteckten Badge, am Badge bestätigt (Auswahl unter ANIMATION, Lauftext, Senden der Liste aus
  Badge Studio, nach der Badge Magic App direkt wieder Badge Studio); das andere hat noch 1–38. Im Speicher
  eine Liste aus Badge Studio (u. a. Bad Apple)
- Paket-Version 2 (Namen) können erst Firmwares ab Patch 41, alle Werkzeuge schreiben nur noch Version 2
  (vom Nutzer so gewollt, keine Versionsprüfung in Badge Studio)
- Offen/bewusst nicht weiter verfolgt: USB im Normalbetrieb (#152, bräuchte einen USB-UART-Adapter)
- Upstream-PR fossasia/badgemagic-firmware#205 „Build with mainline GCC“ (18.10.2026, von arakonon, Commits mit
  noreply-Adresse). Lokaler Klon: `~/Desktop/Programmier Stuff/RandomRepos/badgemagic-firmware-pr`, Remote `fork` = arakonon/badgemagic-firmware.
  Am Badge getestet (mit KEY1-Testpatch, liegt dort im `git stash`). Antworten auf Rückfragen nur mit dem Nutzer
  abgestimmt. Den Speicherleck-Fix (#201) bewusst nicht eingereicht, der Melder will selbst einen PR machen
- `firmware/.git` ist ein lokaler Klon von upstream (vom äußeren Repo ignoriert, nur lokal vorhanden):
  `git -C firmware diff` zeigt die eigenen Änderungen, neue Dateien sind dort untracked

Shell-Skripte laufen auf macOS und Linux und müssen mit dem bash 3.2 von macOS funktionieren (kein `${x,,}`,
kein `mapfile`). Systemabhängiges gehört in `tools/lib.sh`. Linux ist bisher ungetestet (kein Testgerät).

## Fertige Firmware in release/

`release/badgemagic-b1144c.bin` ist die Firmware für Fremde. Nach einer Firmware-Änderung erst aktualisieren, wenn
der Nutzer sie am Badge bestätigt hat: `tools/build_firmware.sh --release`, dann in `release/README.md` den Stand
(Patch-Nummern) anpassen. Die Prüfsumme schreibt das Skript selbst.

## Arbeitsablauf am Badge

- Vor dem Flashen jeder neuen Variante kurz Bescheid geben; ein OK für weitere Flashes der eigenen Builds liegt vor
- Vorher Host-Tests: `tools/hosttest/run_store_sim.sh`
- `tools/flash_firmware.sh` im Hintergrund starten, dann den Nutzer bitten, **KEY2 ca. 3 s zu halten**, bis ein
  Pixel leuchtet. Immer nur ein Flash-Skript gleichzeitig (`pgrep -fl "flash_firmware|wchisp"`)
- Läuft das Skript ohne Bootloader in den Timeout: nicht selbst neu starten, sondern warten, bis der Nutzer
  „bereit“ sagt
- Ob der Bootloader per KEY2 kam (und nicht per C3-Trick), zeigt nur das Skript-Log (macOS: `USB: [21984 17224]`,
  Linux: `4348:55e0`).
  Aussagen wie „geht“ ohne Beleg nicht als bestätigt eintragen
- Badge Studio testen: `.venv/bin/python app/gui.py --no-browser` (Port 8765). Eine laufende Instanz wird
  wiederverwendet, also vorher `pgrep -fl gui.py`
- Start-/Ladebild nie an eine Firmware vor Patch 33 senden (löscht Block 0 des Animationsspeichers)
