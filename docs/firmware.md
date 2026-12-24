# Firmware: Technik, Patches, Erkenntnisse

`firmware/` ist [fossasia/badgemagic-firmware](https://github.com/fossasia/badgemagic-firmware) (Apache-2.0) auf
Basis von upstream-Commit **`b2137f0`** plus den eigenen Änderungen unten. Ziel-Hardware ist die Platine
**B1144C** (CH582M, 11 × 44 LEDs, USB-C, 2 Tasten).

## Hardware

- Platine `B1144C_260404`: USB-C, 2 Tasten, RESET-Taster innen (nur Soft-Reset), Akku 280 mAh fest verlötet
- Platine `B1144C_250901`: gleich bis auf KEY1, der dort gegen VCC schaltet (wie upstream erwartet). Die Firmware
  erkennt das selbst (Patch 37), nur die Tastenrichtung wird einmal unter SETTINGS → KEYS eingestellt
- **CH582M** (RISC-V, BLE). Bootloader BTVER 02.40, Leseschutz ab Werk an → die Original-Firmware lässt sich
  **nicht sichern**, sie ist nach dem ersten Flashen weg
- Pins: KEY1 = PA1 (je nach Platine gegen GND oder VCC, kein externer Widerstand), KEY2 = PB22 (active-low, zugleich Boot-Pin), Ladestatus PA0 (low = lädt),
  Akku-ADC PA5, LED-Charlieplexing in `src/leddrv.c` (T-Pin auf PB6, weil PB23 der RESET-Pin ist)
- USB im Normalbetrieb geht nicht (upstream #152, auch mit offiziellen Builds). Der USB-Bootloader geht

## Bauen

```sh
tools/setup_toolchain.sh          # einmalig: xPack RISC-V GCC 15.2.0 + wchisp nach toolchain/
tools/build_firmware.sh           # → firmware/build/b1144c/badgemagic-ch582.bin
tools/build_firmware.sh --release # zusätzlich nach release/ kopieren, Prüfsumme in release/README.md
tools/hosttest/run_store_sim.sh   # Host-Tests (clang): Encoder, Umwandlung, Upload mit simuliertem Flash
```

Build-Optionen (als `-D…` an `build_firmware.sh`, eigener Build-Ordner je Variante):

| Option | Wirkung |
|---|---|
| `LED_PIN_T_B6` | immer gesetzt, Anpassung an B1144C |
| `-DFLASHTEST=1` | Testmenü GAMES → FTEST, BLETEST, ANIM (Messungen Flash/BLE). **Überschreibt den Animationsspeicher** |
| `-DPINSCAN=1` | Diagnose: zeigt den freien Pin an, der sich ändert (U/D = Pull-up/-down). Sonst KEY1 als `A1` mit dem Pegel bei Pull-up und Pull-down: `HL` = losgelassen, `LL` = gedrückt gegen GND, `HH` = gedrückt gegen VCC |
| `-DDRVTEST=1` | Diagnose: KEY1 lang schaltet LED-Treiber-/Timing-Varianten durch |

Hinweise: Nach Änderungen an `Link.ld` linkt make nicht neu (vorher die `.elf` löschen). Der Linker prüft per
`ASSERT`, dass die Firmware unter 0x30000 bleibt. `src/main.c` und das SDK haben CRLF-Zeilenenden, die bitte
erhalten.

## Flashen

```sh
tools/flash_firmware.sh [datei.bin]   # wartet 5 min auf den Bootloader, dann config reset + flash
```

Bootloader starten: **KEY2 ca. 3 s halten**, bis ein einzelnes Pixel leuchtet (das Badge muss am USB hängen).
Das Skript zeigt die USB-IDs an; `21984` (= `4348:55e0`) ist der Bootloader.

Erstes Flashen (Original-Firmware) oder Firmware hängt: **C3-Trick**, Anleitung mit Foto in der
[README](../README.md#erstes-flashen-der-c3-trick). Hintergrund: Der ROM-Bootloader prüft den Boot-Pin KEY2
(PB22) nur nach einem echten Power-on. Der RESET-Taster löst nur einen Soft-Reset aus (upstream #65), und der
Akku ist fest verlötet. Das Überbrücken von C3 erzwingt den Neustart. Ab Patch 11 springt KEY2 lang per
Software sauber in den Bootloader.

EEPROM (DataFlash, 32 KB) nur lesen: `tools/dump_eeprom.sh`. Layout: 0x0000 „wang“-Header und Bitmaps des alten
Wegs, Config am Ende (0x7ED4–0x7FFE, 299 B; bis Patch 36 ab 0x7ED7, 296 B).

**Absturzanzeige:** Bei einem HardFault zeigt der Badge `C` = mcause und `P` = mepc, KEY1 schaltet auf
`T` = mtval und `S` = sp. Auflösen: `riscv-none-elf-addr2line -e firmware/build/b1144c/badgemagic-ch582.elf <P>`.
KEY2 halten springt auch hier in den Bootloader.

## Animationsspeicher (Code-Flash)

| Bereich | Adresse | Größe |
|---|---|---|
| Firmware | 0x00000–0x2FFFF | < 192 KB (Linker-Check) |
| Animationen | 0x30000–0x6BFFF | 240 KB (`STORE_CAP`) |
| Startbild | 0x6C000 | 8 KB (`SPRITE_CAP`) |
| Ladebild | 0x6E000 | 8 KB |

- Inhalt: Paket mit Inhaltsverzeichnis (bis 32 Einträge, je eigene Bildrate, Wiederholungen und ab Version 2
  ein Name mit bis zu 16 Zeichen), gültig erst nach CRC-Prüfung. Die Firmware liest Version 1 und 2, alle
  Werkzeuge schreiben Version 2 (Firmware vor Patch 41 lehnt das am Ende des Uploads ab, der alte Inhalt ist
  dann schon gelöscht).
  Der Status meldet ab Protokoll 2 die CRC des gespeicherten Pakets (`stored`), daran erkennt Badge Studio,
  ob der Badge noch seine Liste enthält Format im Kopf von `src/store.h`, Animationsformat „ANIM v1“ in `tools/anim_codec.py`
  (C-Encoder/-Decoder in `src/anim.c`, byte-identisch zur Python-Version)
- wchisp löscht beim Flashen nur die belegten Sektoren: Der Speicher übersteht Aus/Ein, den Bootloader und
  Firmware-Updates
- BLE-Upload-Dienst `0xF070`/`0xF071` (Protokoll im Kopf von `src/ble/profile/upload.c`), Fortsetzen nach
  Abbruch, PIN-Prüfung bei SECURITY. Gegenstück: `tools/anim_upload.py`
- Alter Weg (Hersteller-App, `./badge --ble`): Der Badge wandelt die Nachrichten nach dem Empfang ins neue
  Format um (`src/legacyconv.c`, alle 9 Effekte plus Blinken/Lauflicht, bildgenau gegen die alten Effekte geprüft)
- Ohne eigenes Start-/Ladebild laufen die eingebauten (`src/res/default_sprites.c`, erzeugt von
  `tools/make_default_sprites.py`):

![Standard-Start- und Ladebild](img/default_sprites.gif)

**Achtung:** Start-/Ladebild nie an eine Firmware ohne Patch 33 senden. Sie kennt das Ziel-Byte nicht und
löscht Block 0 des Animationsspeichers.

## Eigene Patches gegenüber upstream

Unterschiede zu upstream lassen sich mit einem Klon von upstream (`git checkout b2137f0`) und `diff -r` ansehen.
Jede geänderte upstream-Datei trägt in der ersten Zeile den Hinweis „Geaendert fuer led-badge“ (Apache-2.0 §4b),
neue Dateien „Neu fuer led-badge“. Auch die eigenen Änderungen und neuen Dateien in `firmware/` stehen unter
Apache-2.0. Wer eine weitere upstream-Datei ändert, ergänzt dort dieselbe Zeile.

1. `CH58x_common.h`: `__INTERRUPT` = `interrupt("machine")` statt `"WCH-Interrupt-fast"` (GCC 15 kennt das nicht
   und verwirft das Attribut sonst stillschweigend)
2. `leddrv.c`: Option `LED_PIN_T_B6` (= upstream-PR #193)
3. `main.c`: TMR0 `/6` statt `/2` → ca. 136 Hz statt 45 Hz Bildrate (upstream flimmert sichtbar)
4. `button.c/.h`, `power.c`: Option `KEY1_ACTIVE_LOW` (KEY1 schaltet gegen GND, upstream erwartet active-high).
   Seit Patch 37 automatisch
5. `legacyctrl.c`: upstream-PR #198 (BLE-Uploads bei SECURITY = aus wurden abgelehnt, #190)
6. `Link.ld`: `.noinit` (BLE-`MEM_BUF`) explizit vor `end`, der neue ld legte es sonst in den Heap
7. OFF (#203): auf das Loslassen von KEY1 warten, vorgemerkte GPIO-IRQ-Flags löschen. Laden weckt den Badge
8. `power.c`: `charging_status()` konfiguriert PA0 nicht mehr bei jedem Aufruf (RMW kollidierte mit dem
   LED-Interrupt). **Regel: Port-A/B-Register nie im Hauptkontext per RMW ändern, solange TMR0 läuft**
9. `main.c`: Ladebildschirm per Taste verlassbar
10. `button.c/.h`, `main.c`: `btn_clear_pending()` vor dem Menüstart (Loslassen nach dem Aufwecken wirkte als Tastendruck)
11. `power.c/.h`: `reset_jump()` (KEY2 lang → Bootloader) mit der Sequenz des SDK-HardFault-Handlers inkl.
    `R16_INT32K_TUNE = 0xFFFF`. Nur damit prüft der ROM-Bootloader nach dem Reset KEY2
12. `main.c`: eigener `HardFault_Handler` mit Absturzanzeige
13. `main.c`: Diagnose `PINSCAN`
14. `leddrv.c/.h`, `main.c`: schneller LED-Scan. Die nächste Doppelspalte wird in der Dunkelphase vorberechnet,
    im Leucht-Tick werden nur Register geschrieben (vorher Flackern und ungleiche Helligkeit). Quell-Pin 20 mA,
    Senken 5 mA. Diagnose `DRVTEST`
15. Schriften und Bitmaps `const` (bleiben im Flash, ca. 1,7 KB mehr Heap)
16. `game.c`, `data.c/.h`: Highscore nur im RAM (das Speichern löschte die Seite mit dem Config-Ende)
17. `flashtest.c/.h` (nur `FLASHTEST`): Machbarkeitstest Animationen im Code-Flash
18. `flashtest.c`, `ble/setup.c/.h`, `ble/peripheral.c` (nur `FLASHTEST`): BLE-Durchsatztest, Dienst 0xF060/0xF061,
    Gegenstück war `tools/dev/ble_bulktest.py` (entfernt, in der Git-History bis Commit ac79cdb)
19. `anim.c/.h` (neu): Decoder für „ANIM v1“ (Test-Player GAMES → ANIM nur mit `FLASHTEST`)
20. `store.c/.h` (neu): Animationsspeicher (Schreiben in 256-B-Seiten mit laufendem Löschen, CRC-Prüfung im
    eigenen Task, Fortsetzen, Umwandlung des alten Formats als Zustandsmaschine)
21. `ble/profile/upload.c` (neu), `profile.h`, `main.c`: Upload-Dienst 0xF070/0xF071 mit PIN-Prüfung
22. `player.c/.h` (neu), `main.c`: ANIMATION spielt aus dem Speicher (KEY1 kurz = Pause, KEY2 kurz =
    festhalten/nächster). Fortschrittsanzeige „RX“/„SAVE“/„CHECK“ für beide Upload-Wege
23. `legacyconv.c/.h` (neu): alte Nachricht → Einzelbilder (Effekte aus `animation.c`)
24. `anim.c/.h`: Encoder (`anim_enc_*`)
25. `legacyctrl.c/.h`: Umwandlung nach dem Empfang; kein `RTC_InitTime()` mehr (stellte die RTC um, nach der
    TMOS/BLE läuft → Verbindungsabbruch), Füllpakete nach dem Ende ignoriert, Heap-Überlauf behoben
26. `heap.c` (neu): `_sbrk` mit Grenze (`malloc` liefert NULL statt in den Stack zu wachsen). `bmlist.c`:
    Speicherleck behoben. `ble/setup.c`: BLE-Puffer 251 B × 10, MTU 247. `Link.ld`: `ASSERT` Firmware < 0x30000
27. `main.c`: Uhr per Versatz (`clock_set_time`), RTC bleibt unangetastet. Seit Patch 39 entfernt
28. `main.c`: Menüpunkt SETTINGS (BRIGHTNESS, SECURITY). `config.c`: Config-Seiten vor dem Schreiben löschen
    (upstream schrieb ohne Löschen, Einstellungen gingen verloren)
29. `main.c`: BRIGHTNESS mit 6 Stufen 5/12/25/50/75/100 %
30. `button.h`, `main.c`, `pong.c`: Option `KEY_SWAP_UPDOWN`, Untermenüs richtungsabhängig ohne Umlauf.
    Seit Patch 37 per Menü
31. Diagnosefelder aus `store_status_t` entfernt
32. `life.c/.h` (neu): GAMES → LIFE, Game of Life 44 × 11 als Torus mit Stillstand-/Zykluserkennung und
    Zufallsflecken
33. Eigenes Start- und Ladebild (`store.c/.h`: drei Bereiche, Upload-Ziel-Byte, Befehl 04 = zurücksetzen)
34. Eingebaute Standardbilder (Crewmate) statt FOSSASIA-Logo (`src/res/default_sprites.c/.h`)
35. `main.c`: LIFE steht unter GAMES an erster Stelle
36. `main.c`: SETTINGS → SOURCE zeigt den Repo-Link als Lauftext (`SOURCE_URL`, per `-DSOURCE_URL='"..."'`
    änderbar). `fb_putchar()` schneidet links ab
37. Beide Platinen mit einer Firmware. `button.c/.h`: KEY1 wird je Abfrage einmal mit Pull-up und einmal mit
    Pull-down gelesen, gleich = gedrückt; daraus folgt auch die Richtung (Ruhe-Pull, Weckflanke in `power.c`).
    `config.c/.h`: Felder `key_swap`, `key1_high` und Kennbyte `mark`, alte Config wird übernommen. `main.c`:
    SETTINGS → KEYS (Taste drücken, die hoch sein soll). Ersetzt die Optionen `KEY1_ACTIVE_LOW` und
    `KEY_SWAP_UPDOWN`. Diagnose `PINSCAN` zeigt KEY1 dauerhaft an
38. `power.c`: Tastenabfrage vor dem Shutdown aus, eigener `GPIOA_IRQHandler` (nur Flags löschen). Sonst hing der
    Badge nach OFF gelegentlich dunkel und ließ sich nur per RESET wecken
39. `main.c`, `legacyctrl.c/.h`: CLOCK MODE entfernt, STOPWATCH ist eigener Menüpunkt unter GAMES. Die Uhr
    ließ sich nur über den alten Upload-Weg stellen und war nach jedem OFF weg (die RTC wird beim Start
    zurückgesetzt, der interne 32-kHz-Oszillator wäre als Uhr voraussichtlich zu ungenau, nicht gemessen)
40. `power.c`: `batt_raw2percent()` ganzzahlig. Die Gleitkomma-Version war die einzige Nutzerin der
    Softfloat-Routinen (ca. 6,5 KB), Ergebnis für alle ADC-Werte gleich (auf dem Host verglichen)
41. Animationen mit Namen. `store.c/.h`: Paket-Version 2 (16 B Name je Eintrag hinter dem Inhaltsverzeichnis),
    `store_name()`, Status mit `stored` (CRC des gespeicherten Pakets), Protokoll 2. `player.c/.h`:
    `player_start(fb, item)`, ein einzelner Eintrag läuft in Schleife. `main.c`: Bei mehr als einem Eintrag
    zeigt ANIMATION eine Auswahl (ALL + Namen, ohne Namen „ANIM n“), zu lange Namen laufen unter dem Cursor
    hin und her (`LIST_TICK`), KEY2 lang beim Abspielen führt zurück in die Auswahl
42. `ble/peripheral.c`, `ble/setup.h`, `main.c`: `ble_disable_advertise()` trennt auch eine bestehende
    Verbindung, nach einem Verbindungsende wird nur noch geworben, wenn BT-PAIRING aktiv ist (upstream immer).
    Beim Verlassen von BT-PAIRING aus (außer `ble_always_on`). Vorher blieb das Handy nach einem Upload mit der
    Badge Magic App verbunden und belegte die einzige Verbindung, Badge Studio fand den Badge erst nach Aus/An
    und Handy-Bluetooth aus
43. `info.c/.h` (neu), `power.c/.h`, `main.c`, `Makefile`: Menüpunkt INFO mit Akkuspannung, Prozent und
    Chiptemperatur (`INFO_TICK`, jede Sekunde). `chip_temperature()` schaltet den ADC kurz auf den
    Temperaturfühler und stellt danach die Akkumessung wieder her. Host-Test: `tools/hosttest/run_info_test.sh`

## Erkenntnisse

- Die Firmware läuft im RISC-V-**User-Modus** (Startup setzt MPP nicht). Privilegierte CSRs wie `mstatus` sind
  verboten, Interrupts deshalb über `PFIC->IRER` abschalten
- **TMOS/BLE nie länger als ca. 10–20 ms blockieren**, schon 0,1 s trennte Verbindungen (z. B. CRC über 64 KB
  im GATT-Callback). Lange Arbeit in Schritte von ca. 5 ms aufteilen
- Jeder `EEPROM_READ` kostet Millisekunden (setzt den Flash-Controller zurück), also wenige große Lesezugriffe
- Code-Flash: Löschen max. 17 ms je 4-KB-Block, Schreiben ca. 78 KB/s. Währenddessen steht die CPU, die Anzeige
  flackert kurz (LED-Interrupt im RAM hilft nicht)
- BLE-Durchsatz: mit 15 ms Verbindungsintervall ca. 16–23 KB/s (240 KB in ca. 14 s). macOS akzeptiert 15 ms nur
  mit Min = Max. **bleak hat bei Writes ohne Antwort keine Flusskontrolle**, deshalb vor jedem Paket
  `canSendWriteWithoutResponse()` abfragen (macht `anim_upload.py`)
- Kompression „ANIM v1“: pro Bild das kürzeste aus XOR zum Vorbild, Lauflängen in Schlangenlinie oder
  Wiederholung. Bad Apple (6572 Bilder, 3:39 min) = 64.750 B, also 9,9 B/Bild; lzma wäre nur ca. 10 % kleiner.
  Vergleich der Verfahren: `tools/dev/codec_study.py` (entfernt, in der Git-History bis Commit ac79cdb)
- RAM: Heap + Stack ca. 6,6 KB frei (BLE-Puffer 8 KB)
- Nicht belegte Interrupt-Handler des SDK sind Endlosschleifen (`j .`). Wer einen Interrupt freigibt, braucht
  einen eigenen Handler. Das Umschalten eines Pulls ist für die GPIO-Flankenerkennung eine echte Flanke
- Code-Flash: Die Firmware belegt ca. 184 KB von 192 KB (0x30000), seit Patch 40 wieder ca. 8 KB frei.
  Gleitkomma meiden, schon eine Rechnung zieht die Softfloat-Routinen mit
- Tempo des alten Wegs: Takt = 200 ms − 25 ms × (Tempo − 1), im Modus Animation steht jedes 44 px breite
  Bild 5 Takte
