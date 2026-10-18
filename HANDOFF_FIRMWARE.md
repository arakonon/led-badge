# Handoff: Open-Source-Firmware auf dem LED-Badge

Stand: 18.10.2026, ca. 13:05. Für einen neuen Chat: diese Datei lesen, bei Bedarf auch `~/led-badge/README.md`.
Nutzer spricht Deutsch. Commits ohne Claude als Co-Author (globale CLAUDE.md), committen/pushen nur, wenn der Nutzer
darum bittet. `~/led-badge` ist seit 17.10. ein
Git-Repo, **privat auf GitHub: https://github.com/arakonon/led-badge** (Branch `main`). Es versioniert auch die Dateien
in `firmware/` als normale Dateien. `firmware/.git` (Upstream-Verlauf) bleibt trotzdem erhalten und wird vom äußeren
Repo ignoriert. Toolchain, wchisp, `.venv`, `upstream/` und Builds stehen in `.gitignore`.
`~/led-badge/firmware` ist zusätzlich ein Git-Klon von upstream mit lokalen, nicht committeten Änderungen (`git diff`; die neuen
Dateien `src/anim.c/.h`, `flashtest.c/.h`, `store.c/.h`, `player.c/.h`, `legacyconv.c/.h`, `heap.c` und
`ble/profile/upload.c` sind dort untracked, also nur in `git status` sichtbar). Im äußeren Repo ist alles committet.

## Aktueller Stand
- Die **Open-Source-Firmware** [fossasia/badgemagic-firmware](https://github.com/fossasia/badgemagic-firmware) läuft auf
  dem Badge. Die **OEM-Firmware ist weg**, ein Backup war wegen des Leseschutzes nicht möglich (Nutzer hat zugestimmt)
- Auf dem Badge (seit 18.10., 12:49): `~/led-badge/firmware/build/b1144c/badgemagic-ch582.bin` = **Standard-Build ohne
  FLASHTEST** (master `b2137f0` + Patches 1–16 und 20–35, s. u.). Eigenes Startbild am Badge getestet (läuft). Helligkeitsstufen 5 %/12 % passen (Nutzer).
  Im Speicher: Testinhalte.
  **SECURITY ist am Badge wieder AUS**
- Menüpunkt **SETTINGS** (ersetzt SECURITY im Hauptmenü): BRIGHTNESS (live, gespeichert) und SECURITY. Am Badge
  getestet: Helligkeit bleibt nach OFF/Ein erhalten, PIN-Schutz für beide Upload-Wege, falsche PIN wird abgelehnt
- Badge Studio: Quellen **Medien (Video/GIF/Bild) / Text / Zeichnen**, nur noch Open-Source-Firmware (Hersteller-Umschalter entfernt),
  PIN-Feld, beim Zeichnen „Neues Bild übernimmt das aktuelle“ (Standard an). Text und Zeichnung per Studio an den
  Badge gesendet (getestet). Die alten Werkzeuge für die Hersteller-Firmware liegen unverändert in `legacy/`
  (`legacy/gui.py` auf Port 8766 mit `legacy/gui/`, `legacy/video.py`, `legacy/pong.py`)
- **Umbau „Animationen im Code-Flash“ ist fertig und am Badge getestet** (Patches 20–27):
  - Animationsspeicher 256 KB ab 0x30000 mit Inhaltsverzeichnis (bis 32 Einträge, je eigene Bildrate und
    Wiederholungen), gültig erst nach CRC-Prüfung (Format im Kopf von `src/store.h`)
  - Neuer BLE-Upload-Dienst 0xF070/0xF071 mit Fortsetzen nach Abbruch (getestet: Abbruch bei 39 KB, zweiter Lauf
    setzte bei 40,6 KB fort), Gegenstück `tools/anim_upload.py`
  - ANIMATION spielt nur noch aus dem Flash (`src/player.c`), KEY1 kurz = Pause, KEY2 kurz = festhalten/nächster
  - Alter Weg (Hersteller-App, `badge --ble`): der Badge wandelt nach dem Empfang ins neue Format um
    (`src/legacyconv.c`, alle 9 Effekte plus Blinken/Lauflicht, bildgenau gegen die alten Effekt-Funktionen getestet)
  - Speicher übersteht Aus/Ein, Bootloader und **Firmware-Updates** (am Badge geprüft, 17.10., 22:28)
  - Anzeige beim Empfang: „RX xx %“, beim Umwandeln „SAVE xx %“, beim Prüfen „CHECK“, danach „SAVED / BT OFF“
  - FTEST/BLETEST/ANIM sind aus dem Menü (nur noch mit `-DFLASHTEST=1`, **überschreiben dann den Speicher**)
- Mac-Seite fertig: `tools/anim_upload.py`, `badge --anim`, `video.py` (nur noch Open Source, `--os` wird still
  akzeptiert), Badge Studio (Echtzeit / Jedes N-te / Zeitraffer, Größe exakt im Browser berechnet). Alles am Badge getestet
- **USB geht im Normalbetrieb nicht** (Upstream-Bug #152, auch mit den offiziellen Builds; der Badge taucht gar nicht
  am USB auf). Der Bootloader per USB funktioniert (KEY2 lang, am 17.10. mehrfach per USB-Log belegt)
- Geprüft und verworfen (17.10., 23:40): LED-Interrupt komplett im RAM (Flackern beim Flash-Schreiben blieb, die
  CPU steht im ROM-Code offenbar ganz, kostete 656 B Heap) und `TxNumEvent` 4 (20 statt 16–18 KB/s, im
  Rauschen). Beides zurückgenommen. Das Flackern beim Upload findet der Nutzer optisch gut

## Nächste Schritte
1. Wunschliste des Nutzers (18.10.) ist umgesetzt: Tasten tauschen, Game of Life, Bilder im Studio, eigenes Start-
   und Ladebild (Patch 33), Crewmate als Standard (Patch 34). Eigenes Startbild und die eingebauten Standardbilder
   am Badge bestätigt (Nutzer: „passt“). Danach (18.10.): LIFE an erster Stelle unter GAMES (Patch 35, geflasht,
   Bootloader per KEY2 belegt, Menü am Badge noch nicht ausdrücklich bestätigt) und App-Effekte im Studio-Text
   (s. „Projekt-Kontext“)
2. Offen: Text mit App-Effekten aus dem Studio ans Badge senden und mit der Vorschau vergleichen (am Badge
   BT-PAIRING wählen). Senden ist derselbe Weg wie bei Zeichnen/Medien, nur die Bildberechnung ist neu
3. Achtung: Start-/Ladebild nie an eine Firmware vor Patch 33 senden. Die kennt das Ziel-Byte nicht und löscht beim
   Beginn Block 0 des Animationsspeichers (`anim_upload` bricht danach ab, weil `target` im Status fehlt)
4. USB-Problem #152: bräuchte einen USB-UART-Adapter, den der Nutzer nicht hat. Nicht weiter verfolgen
5. Alles committet und gepusht (18.10.2026, ca. 13:05: bis Patch 35 und Studio-Text mit App-Effekten)

## Ergebnisse Umbau (17.10.2026, am Badge gemessen)
- **Verbindungsabbruch beim alten BLE-Upload** hatte drei Ursachen, alle behoben: (a) `legacy_ble_rx()` stellte beim
  Abschluss per `RTC_InitTime()` die RTC um, nach der TMOS und BLE laufen; die Antwort aufs letzte Datenpaket kam
  nie (Upstream-Fehler, fiel bei „Hallo“ nicht auf, weil danach keine Füllpakete mehr kamen). Jetzt nur ein Versatz
  für die Uhr (`clock_set_time()` in `main.c`). (b) Füllpakete nach dem Ende schrieben über `data = NULL`.
  (c) Die Umwandlung blockierte TMOS zu lange
- **Jeder `EEPROM_READ` kostet Millisekunden** (setzt den Flash-Controller zurück): 18 Aufrufe = 147 ms am Stück.
  Deshalb liest `lconv_open()` eine Nachricht mit einem einzigen Aufruf. Umwandlungsschritte sind jetzt auf ca.
  5 ms begrenzt (gemessen max. 9,4 ms), mit 1,25 ms Pause dazwischen. Abschluss im GATT-Callback: 37,5 ms
- **Regel: TMOS nie länger als ca. 10–20 ms blockieren**, schon 0,1 s trennte Verbindungen
- Encoder in C (`anim_enc_*` in `src/anim.c`) arbeitet auf Bitfeldern in Schlangenlinie, Ausgabe byte-identisch mit
  `tools/anim_codec.py` (Bad Apple: 64.750 B)
- RAM: `end` = 0x20009DFC, Heap + Stack 6,6 KB (BLE-Puffer jetzt immer 8 KB, MTU 247). `malloc` liefert dank eigenem
  `_sbrk` (`src/heap.c`, 1 KB Abstand zum Stack) jetzt NULL statt still in den Stack zu wachsen. Umwandlung braucht
  nur die gerade bearbeitete Nachricht (2 B je Spalte)

## Ergebnisse Schritt 1: Grenzen aus dem Code (17.10.2026, noch nicht am Badge gemessen)
- **RAM:** Heap + Stack teilen sich `end` 0x2000927C bis `_eusrstack` 0x2000B800 = **9604 B**. `_sbrk` kommt aus libnosys
  und prüft **keine Grenze**: `malloc` liefert nie NULL, der Heap wächst still in den Stack (Absturz oder Datenmüll
  statt „malloc failed“). Der Stackbedarf ist unbekannt, deshalb ist der nutzbare Heap ungefähr 7–8 KB (Annahme)
- **Speicherleck (upstream):** `bmlist_drop()` (`src/bmlist.c`) ruft `free(bm)` statt `bm_free(bm)` auf, die
  Pixelpuffer bleiben liegen. `reload_bmlist()` läuft bei **jedem** Wechsel in ANIMATION. Jeder Aufruf verliert also
  alle geladenen Bitmaps (16 B je 8 Spalten). Bei großen Nachrichten droht nach wenigen Menüwechseln ein Absturz
- **RAM-Bedarf:** Angezeigt wird aus RAM: je Nachricht `bm_new` mit 2 B je Spalte (16 B je Byte-Spalte) + 36 B Struct,
  dazu beim Laden kurzzeitig 11 B je Byte-Spalte. Der BLE-Upload puffert 64 + 11·N B (N = Summe der Byte-Spalten),
  **während die alten Bitmaps noch im RAM liegen**. Grobe Schätzung ohne Leck: Upload ca. 27·N ≤ 7,5 KB → N ≈ 270
  Byte-Spalten ≈ 49 Frames insgesamt (wenn alte und neue Nachrichten gleich groß sind). Nur die Anzeige: N ≈ 450
- **Folgerung:** Den BLE-Empfang direkt in den DataFlash zu schreiben, hilft allein wenig. Der größere Posten ist die
  Anzeige mit 16 B je Byte-Spalte. Für große Animationen müsste die Anzeige die Frames bei Bedarf aus dem DataFlash lesen
- **Protokoll:** `sizes` werden mit vollen 16 Bit summiert, die 255-Spalten-Grenze der OEM-Firmware gilt hier nicht.
  **ANIMATION nutzt 44 px breite Frames** (`LED_COLS`, `ani_animation()`), die OEM-Firmware 48 px. Die 48-px-Frames von
  `badge.py` laufen hier also versetzt
- **Tempo:** Takt = 200 ms − 25 ms · s (s = Tempo-Nibble 0..7 = `speed`−1 in `badge.py`). ANIMATION zeigt jedes Frame
  5 Takte lang → 1000/875/750/625/500/375/250/125 ms je Frame für speed 1..8. FIXED: 44 Takte je Frame
- **DataFlash:** Die Config (296 B) liegt bei **0x7ED7–0x7FFE**. Gelöscht wird in 256-B-Seiten, die Nachrichten müssen
  also unter 0x7E00 bleiben (≤ 2926 Byte-Spalten, RAM ist viel enger). Verdacht (ungeprüft): `data_write_highscore()`
  löscht die Seite 0x7F00–0x7FFF und damit den hinteren Teil der Config → CRC falsch → Fallback-Config

## Ergebnis Machbarkeitstest Code-Flash (17.10.2026, am Badge gemessen)
- 215 KB (2500 Frames, 54 Blöcke à 4 KB): **Löschen 951 ms** (max. 17 ms je Block), **Schreiben 2746 ms** (max. 8 ms je
  704-B-Paket, ca. 78 KB/s), **Verify OK**, Rückgabecodes 0, kein Entsperren nötig (U0). Firmware-Ende 0x2CFD0
- Während Löschen/Schreiben flackert die Anzeige deutlich (CPU steht bis 17 ms). Für den Nutzer okay
- Wiedergabe aus dem Speicherabbild bei 10/25/50/100 FPS sauber, zählt bis 2500
- wchisp löscht beim Firmware-Flashen nur die nötigen Sektoren (181 × 1 KB). Ein Animationsbereich ab 0x30000 übersteht
  Firmware-Updates also (später am Badge geprüft)
- Kapazität 0x30000–0x6FFFF = 256 KB: mit 88 B/Frame ca. 2970, gepackt (60,5 B) ca. 4300 Frames. Für Bad Apple
  (ca. 5000+ Frames) braucht es Kompression. Engpass ist jetzt der BLE-Upload (Durchsatz noch unbekannt)

## Ergebnis BLE-Durchsatztest (17.10.2026, am Badge gemessen, je 64 KB, alle CRCs OK)
- 30 ms Intervall: 12–14 KB/s. **15 ms: 22,5–23,7 KB/s → 256 KB in ca. 11 s.** Mit oder ohne Flash-Schreiben gleich
  schnell, der Flash bremst nicht. PHY ist von sich aus 2M, DLE-Anfrage ändert nichts (LL meldet ohnehin 251 B)
- macOS nimmt 15 ms nur mit Min = Max = 15 ms an (12/24 wurde zu 30 ms)
- Pro Verbindungsereignis kommen nur ca. 2–3 ms Funkzeit an: 1,45 Pakete à 239 B, 3 à 100 B, 6,2 à 20 B.
  Ursache unklar (macOS-Ereignislänge oder `TxNumEvent = 1` am Badge, ungetestet)
- **bleak hat bei Writes ohne Antwort keine Flusskontrolle:** macOS verwirft Pakete stillschweigend, wenn seine
  Warteschlange voll ist. Lösung: vor jedem Paket `peripheral.canSendWriteWithoutResponse()` abfragen (im Skript)
- **Im BLE-/TMOS-Kontext nichts lange blockieren:** CRC über 64 KB (ca. 0,1 s) im GATT-Callback trennte die Verbindung.
  Flash-Löschen (17 ms) und -Schreiben je 256 B im Callback sind dagegen unkritisch

## Ergebnis Animationsformat „ANIM v1“ (17.10.2026, am Badge getestet)
- **Bad Apple komplett (6572 Frames, 30 FPS, 3:39 min, stretch) = 64.750 B** (9,9 B/Frame, 16 % von roh). Per BLE
  (`--fast`) in 2,7 s hochgeladen, CRC OK. **Läuft flüssig, Tempo passt, Bild gut erkennbar** (Nutzer)
- Verfahren je Frame das kürzeste aus: XOR zum vorigen Frame (Abstände Exp-Golomb), Lauflängen in Schlangenlinie,
  Wiederholung. lzma als theoretischer Bestwert wäre nur ca. 10 % kleiner. Bei dieser Dichte passen ca. 26.000 Frames
  (ca. 14 min bei 30 FPS) in 256 KB. crop statt stretch: gleich groß (64,6 KB)
- Werkzeuge: `tools/codec_study.py` (Vergleich der Verfahren, Frames werden in `tools/.frames_*.pkl` zwischengespeichert),
  `tools/anim_codec.py` (Video → .anim, prüft per Decoder), `anim/badapple_stretch.anim`. Upload:
  `tools/ble_bulktest.py --fast --file anim/badapple_stretch.anim` (am Badge GAMES → BLETEST)
- C-Decoder auf dem Mac gegen den Python-Decoder geprüft (identisch, inkl. Neustart am Ende):
  `clang -I firmware/src <test>.c firmware/src/anim.c`
- Übersteht Aus/Ein, den Bootloader und Firmware-Updates (am Badge geprüft)
- Ein Upload brach einmal mittendrin mit „disconnected“ ab. Gelöst durch Fortsetzen nach Abbruch im Upload-Dienst
  (Patch 21, `tools/anim_upload.py`)

## Arbeitsablauf
- **Bauen:**
  ```
  cd ~/led-badge/firmware && PATH=~/led-badge/tools/xpack-riscv-none-elf-gcc-15.2.0-1/bin:$PATH make -j8 \
    PREFIX=riscv-none-elf- KEY_COUNT=2 BUILD_DIR=build/b1144c \
    CPU="-march=rv32imac_zicsr_zifencei -mabi=ilp32 -msmall-data-limit=8 -DLED_PIN_T_B6=1 -DKEY1_ACTIVE_LOW=1 -DKEY_SWAP_UPDOWN=1" \
    OPT="-Os -std=gnu17 -Wno-error=incompatible-pointer-types -Wno-error=int-conversion"
  ```
  Das ist der normale Build (ohne FTEST/BLETEST). Testmenü nur mit `-DFLASHTEST=1` und `BUILD_DIR=build/b1144c-ft`,
  das überschreibt aber den Animationsspeicher. Der Linker prüft per `ASSERT`, dass die Firmware unter 0x30000 bleibt.
  **Host-Tests vor dem Flashen:** `~/led-badge/tools/hosttest/run_store_sim.sh` (Encoder, Umwandlung, Upload mit
  simuliertem Flash, meldet doppelt beschriebene Flash-Wörter)
  Das Makefile linkt bei Änderungen an `Link.ld` nicht neu, dann vorher `build/b1144c/badgemagic-ch582.elf` löschen.
  Dateien in `src/main.c` und im SDK haben CRLF-Zeilenenden, die bitte erhalten (Python mit `newline=''`)
- **Flashen:** `~/led-badge/tools/isp_flash.sh <bin>` im Hintergrund starten. Das Skript wartet 5 min (Echtzeit) auf den
  Bootloader (`4348:55e0`, PID 21984) und macht dann `config reset` + `flash`. Den Nutzer bitten, **KEY2 ca. 3 s zu
  halten**, bis ein einzelnes Pixel leuchtet. Ob der Bootloader per KEY2 (und nicht per C3) kam, zeigt nur das Log
  des Skripts (`USB: [21984 17224]`). Aussagen wie „geht“ ohne diesen Beleg nicht als bestätigt eintragen. Fallback, wenn die Firmware hängt: **KEY2 halten + C3 mit der Pinzette
  kurz überbrücken** (C3 = kleines Bauteil zwischen IC1 und RESET-Taster, Foto: `~/led-badge/vorschau/c3_usb-c_upstream.png`).
  **Immer nur ein Flash-Skript gleichzeitig** (`pgrep -fl "isp_flash|wchisp"`). wchisp hängt gern nach „Device reset“,
  das Skript beendet es dann selbst. Läuft es ohne Bootloader in den Timeout, nicht von selbst neu starten, sondern
  warten, bis der Nutzer „bereit“ sagt (zweimal passiert, weil er nicht am Badge war). Vor dem Flashen jeder neuen Variante kurz Bescheid geben; ein OK für weitere
  Flashes der eigenen Builds liegt grundsätzlich vor
- **Badge Studio testen:** `.venv/bin/python gui.py --no-browser` (Port 8765), im Browser `http://localhost:8765/`.
  `legacy/gui.py` kennt kein `--help`, startet also sofort (Port 8766) und öffnet den Browser
- **EEPROM (DataFlash) nur lesen:** `~/led-badge/tools/isp_eeprom_dump.sh`. Layout: 0x0000 „wang“-Header (64 B) und
  Bitmaps, Config am Ende (0x7ED7–0x7FFE, 296 B), Highscore 0x7FF8 (ab Patch 16 nicht mehr benutzt)
- **Absturzanzeige:** Bei einem HardFault zeigt der Badge `C`=mcause und `P`=mepc an, KEY1 schaltet auf `T`=mtval und
  `S`=sp um. Auflösen mit `riscv-none-elf-addr2line -e build/b1144c/badgemagic-ch582.elf <P>`
- **Menü (2 Tasten):** KEY2 kurz = hoch, KEY1 kurz = runter (mit `KEY_SWAP_UPDOWN`, beim Badge des Nutzers liegen die
  Tasten so), KEY1 lang (0,5 s) = auswählen, KEY2 lang (~1 s) = zurück, KEY2 > 2 s = Bootloader. Untermenüs ohne Umlauf.
  In ANIMATION: KEY1 kurz = Pause, KEY2 kurz = Eintrag festhalten / nächster.
  GAMES = LIFE, SNAKE, FLAPPY, PONG (Test-Build zusätzlich FTEST, BLETEST, ANIM, die überschreiben 0x30000 ff.).
  LIFE: KEY1 kurz = Pause, KEY2 kurz = neues Feld, KEY1 lang = Tempo 50/100/200/400 ms, KEY2 lang = Menü
- **Diagnose-Firmware Pin-Scanner:** zusätzlich `-DPINSCAN=1` bauen. Sie zeigt den freien Pin an, der sich ändert,
  mit U/D für Pull-up/Pull-down

## Lokale Patches in `~/led-badge/firmware` (alle über `git diff` sichtbar)
1. `CH58x_common.h`: `__INTERRUPT` = `interrupt("machine")` statt `"WCH-Interrupt-fast"`. GCC 15 kennt das nicht und
   würde das Attribut stillschweigend verwerfen. HPE bleibt per INTSYSCR=0x3 an, das ist unkritisch. Geprüft: IRQs enden mit `mret`
2. `leddrv.c`: Option `LED_PIN_T_B6` (= Upstream-PR #193). B1144C braucht J/K wie Standard (PB15/PB14), T aber auf PB6,
   denn PB23 ist der RESET-Pin. Standard-Build: Spalten 38–39 dunkel. REV3-Build: Spalten 18–21 dunkel
3. `main.c`: TMR0 `/6` statt `/2` → ca. 136 Hz statt 45 Hz Bildrate (upstream flimmert sichtbar)
4. `button.h/.c`, `power.c`: Option `KEY1_ACTIVE_LOW`. KEY1 = PA1, schaltet aber gegen GND (Pin-Scanner zeigte „A1 U“).
   Upstream erwartet active-high mit Pull-down, deshalb ging KEY1 gar nicht
5. `legacyctrl.c`: Upstream-PR #198 (BLE-Uploads bei SECURITY=aus wurden abgelehnt, #190)
6. `Link.ld`: `.noinit` (BLE-`MEM_BUF`, 6 KB) explizit vor `end` gelegt. Der neue ld setzte die verwaiste Sektion hinter
   `end`, also in den malloc-Heap. Folge: Absturz bei ANIMATION. Der MRS-Build legt `.noinit` vor `.bss`
7. OFF (#203): Warten auf das Loslassen von KEY1 plus 50 ms vor `poweroff()`. In `poweroff()` vorgemerkte GPIO-IRQ-Flags
   löschen. PA0-Ladestatus bleibt Weckquelle (Nutzerwunsch: Aufwachen beim Anstecken)
8. `power.c`: `charging_status()` ruft nicht mehr `GPIOA_ModeCfg()` auf, PA0 wird einmal in `power_init()` konfiguriert.
   Grund: Das Read-Modify-Write auf PA_DIR/PD_DRV im Hauptkontext kollidiert mit dem LED-Interrupt, dann glitchen
   Port-A-Zeilen heller. **Regel: Port-A/B-Register nie im Hauptkontext per RMW ändern, solange TMR0 läuft**
9. `main.c`: Ladebildschirm (`disp_charging`, „FOSSASIA badge magic“, erscheint beim Laden am USB) per Taste verlassbar
10. `button.c/.h` + `main.c`: `btn_clear_pending()` vor dem Menüstart. Sonst wirkte das Loslassen von KEY1 nach dem
    Aufwecken als „KEY1 kurz“ nach: Cursor springt von ANIMATION auf OFF, KEY1 lang wählt dann OFF
11. `power.c/.h`: `reset_jump()` (KEY2 lang → Bootloader) macht die Sequenz des SDK-`HardFault_Handler` (`CH58x_sys.c`):
    IRQs per `PFIC->IRER` aus, LEDs aus, `FLASH_ROM_SW_RESET()`, **`R16_INT32K_TUNE = 0xFFFF`**, dann Software-Reset.
    **Nur mit dem INT32K-Schritt prüft der ROM-Bootloader nach dem Reset KEY2.** Ein reiner `SYS_ResetExecute()` und
    ein Watchdog-Reset starten nur die Firmware neu (getestet). Upstream springt nach `0x00`. Der Startup-Code wirft
    im User-Modus bei `csrw 0xbc0` eine Exception und landet so im SDK-Handler. Die eigene Absturzanzeige (Patch 12)
    ersetzt diesen Handler, deshalb steht die Sequenz jetzt direkt in `reset_jump()`. Per USB bestätigt am 17.10., 20:02
12. `main.c`: eigener `HardFault_Handler` mit Absturzanzeige (s. o.), KEY2 halten ruft dort `reset_jump()` auf
13. `main.c`: Diagnose `PINSCAN` (nur mit `-DPINSCAN=1`)
14. `leddrv.c/.h` + `main.c` (TMR0-ISR): **schneller LED-Scan.** Vorher berechnete der Interrupt die Pin-Werte im
    Leucht-Tick aus dem Flash. Das fraß bei 12 kHz (ca. 83 µs je Tick) einen schwankenden Teil der Leuchtdauer, Folge:
    Flackern und ungleiche Helligkeit. Jetzt berechnet `led_prepare2dcol()` die nächste Doppelspalte in Tick 3
    (Dunkelphase) vor, `led_show()`/`leds_off()` schreiben im Leucht-Tick nur noch die Register (im Flash reicht das,
    eine RAM-Variante per `__HIGH_CODE` war nicht nötig).
    Treiber: nur der Quell-Pin der Doppelspalte mit 20 mA, die Senken mit 5 mA. Das war im Test die beste Variante.
    Diagnose-Build mit `-DDRVTEST=1`: Im Menü schaltet KEY1 lang zwischen Treiber- und Timing-Varianten um (Ziffer
    oben rechts, s. `leddrv.h`)
15. RAM sparen: Schriften (`font.c/.h`, `font3x5.c/.h`) und Bitmaps (`src/res/*.xbm`, `xbm_t.bits`) sind `const`,
    bleiben also im Flash statt in `.data`. Zusammen mit Patch 14 ca. 1,7 KB mehr Heap als vorher (`.data` 2848 → 1392 B).
    Getestet: kein Flackern, Bitmaps normal

16. `game.c`, `data.c/.h`: Highscore wird nicht mehr im DataFlash gespeichert, nur noch im RAM bis zum Ausschalten
    (Nutzerwunsch). Grund: Das Löschen bei 0x7FF8 traf die 256-B-Seite mit dem Config-Ende. Seit 17.10. auf dem Badge

17. `flashtest.c/.h` + `main.c` (GAMES → FTEST, nur mit `-DFLASHTEST=1`): Machbarkeitstest Animationen im Code-Flash.
    Löscht 0x30000–0x65FFF, schreibt 2500 Frames à 88 B (fb-Format), prüft sie und spielt sie direkt aus dem Flash ab
    (10/25/50/100 FPS). Nur noch im Test-Build (`-DFLASHTEST=1`, `build/b1144c-ft`), überschreibt den Animationsspeicher

18. `flashtest.c`, `ble/setup.c/.h`, `ble/peripheral.c` + `main.c` (GAMES → BLETEST, nur mit `-DFLASHTEST=1`):
    BLE-Durchsatztest. Eigener Dienst 0xF060/Kennwert 0xF061 (Protokoll im Kopf von `flashtest.c`), schreibt beim
    Empfang direkt in den Flash ab 0x30000 (löscht 4-KB-Blöcke laufend mit), CRC32 am Ende im eigenen Task in
    4-KB-Stücken. In dieser Variante `BLE_BUFF_LEN` 251 (MTU 247), `BLE_BUFF_NUM` 10, `BLE_MEMHEAP_SIZE` 8 KB.
    Start-Flags: 1 = Flash, 2 = 15 ms anfordern (Min = Max = 12), 4 = 2M PHY, 8 = `LL_SetDataLength(251)`
    (Funktion ist nicht im Header, Signatur per Disassemblierung). Mac-Seite: `~/led-badge/tools/ble_bulktest.py`

19. `anim.c/.h` (neu) + `flashtest.c` + `main.c` (GAMES → ANIM, nur mit `-DFLASHTEST=1`): Decoder und Player für das
    Format „ANIM v1“ (Beschreibung im Kopf von `tools/anim_codec.py`). Spielt ab 0x30000 aus dem Flash, Timing absolut
    ab Startzeit (kein Wegdriften), am Ende von vorn. KEY1 kurz = Pause, KEY2 kurz = von vorn, KEY2 lang = Menü.
    Nach BLETEST startet KEY1 lang die empfangene Animation. RAM: nur `anim_t` (ca. 120 B)

20. `store.c/.h` (neu): Animationsspeicher ab 0x30000 (Abschluss-Eintrag, Paket mit Inhaltsverzeichnis), Schreiben
    in 256-B-Seiten mit laufendem Löschen, CRC-Prüfung im eigenen Task, Upload-Zustand (Fortsetzen), Umwandlung der
    alten Daten als Zustandsmaschine (Probelauf für Größe, dann Schreiben; kürzt, wenn der Platz nicht reicht;
    kurze Nachrichten bekommen Wiederholungen für mind. 3 s). Diagnose im Status: `step_max`, `rx_done`
21. `ble/profile/upload.c` (neu) + `profile.h` + `main.c`: Upload-Dienst 0xF070/0xF071 (Protokoll im Dateikopf),
    prüft bei SECURITY die PIN (`legacy_is_authorized()`)
22. `player.c/.h` (neu) + `main.c`: ANIMATION spielt aus dem Speicher; bmlist, ANI_NEXT_STEP/MARQUE/FLASH entfallen.
    Fortschrittsanzeige (`disp_progress`, `progress_begin/end`) für beide Upload-Wege
23. `legacyconv.c/.h` (neu): alte Nachricht aus dem DataFlash → Einzelbilder (Effekte aus `animation.c`, Blinken
    500 ms, Lauflicht 100 ms, Bildabstand = ggT der Takte)
24. `anim.c/.h`: Encoder (`anim_enc_*`, `anim_header`) zusätzlich zum Decoder
25. `legacyctrl.c/.h`: Umwandlung nach dem Empfang, Fortschritt, kein `RTC_InitTime()` mehr (Verbindungsabbruch),
    Füllpakete nach dem Ende ignoriert (vorher Schreiben über NULL), Heap-Überlauf beim letzten Paket behoben
26. `heap.c` (neu): `_sbrk` mit Grenze. `bmlist.c`: Leck behoben (`bm_free`). `ble/setup.c`: BLE-Puffer 251 B × 10,
    8 KB immer (vorher nur FLASHTEST). `Link.ld`: `ASSERT` Firmware < 0x30000
27. `main.c`: Uhr per Versatz (`clock_set_time`), RTC bleibt unangetastet
28. `main.c`: Menüpunkt SETTINGS (BRIGHTNESS = `badge_cfg.led_brightness`, erst 4 Stufen, seit Patch 29 sechs, SECURITY als Unterpunkt).
    `config.c`: `cfg_writeflash()` löscht die DataFlash-Seiten 0x7E00–0x7FFF vor dem Schreiben (upstream schrieb ohne
    Löschen, Einstellungen gingen dadurch vermutlich verloren). Nach dem Fix bleibt die Helligkeit erhalten (getestet)
29. `main.c`: BRIGHTNESS mit 6 Stufen 5/12/25/50/75/100 %. Werte 0..3 wie upstream (Leuchtdauer 4/3/2/1 von 4 Ticks à
    83 µs), neu 4 = 12 % (40 µs) und 5 = 5 % (15 µs): die LEDs gehen im Tick 0 nach `mDelayuS()` wieder aus
    (`bright_order` im Menü sortiert dunkel → hell)

30. `button.h`, `main.c`, `pong.c`: Option `KEY_SWAP_UPDOWN` (`KEY_UP`/`KEY_DOWN`) tauscht nur die Richtungen (Menü,
    Helligkeit, Pong inkl. Dauerdrücken). Rollen (KEY1 lang = auswählen, KEY2 lang = zurück, Bootloader) bleiben.
    Alle Untermenüs per `nav_bind()` richtungsabhängig ohne Umlauf (vorher schalteten beide Tasten nur weiter).
    Am Badge bestätigt (Hauptmenü, Pong; SECURITY nach dem Fix noch nicht ausdrücklich bestätigt)
31. Diagnosefelder `step_max`/`rx_done` aus `store_status_t` entfernt (`anim_upload.py` liest weiter nur die
    ersten `STATUS.size` Bytes, kommt also auch mit älterer Firmware klar)
32. `life.c/.h` (neu, GAMES → LIFE): Game of Life 44×11 als Torus, Start mit 35 % Zufall. Stillstand/Zyklus: kurze
    Perioden ≤ 16 sofort (Hash-Ring), lange (Gleiter) nach Brent. Danach „Mischung“ (Nutzerwunsch): nach 1 s fällt
    ein 6×6-Zufallsfleck ins Bild, nach 5 Flecken oder wenn alles tot ist nach 3 s neues Feld (Simulation: Vollfeld
    alle ca. 65 s, im Mittel 41 lebende Zellen). Tempo wird beim Umschalten 0,7 s angezeigt. Kleinere Startmuster
    getestet und verworfen (sterben schneller, das 11 Zeilen hohe Feld ist der Engpass). Start mit 200 ms,
    gewähltes Tempo bleibt bis zum Ausschalten (Nutzerwunsch)
33. Eigenes Start- und Ladebild: `store.c/.h` kennt drei Bereiche gleichen Aufbaus (`areas[]`): Animationen
    0x30000–0x6BFFF (`STORE_CAP` jetzt 240 KB − 256), Startbild 0x6C000 und Ladebild 0x6E000 (je 8 KB,
    `SPRITE_CAP`, nur erster Paket-Eintrag). `store_sprite()`, `store_clear()`, `store_up_begin(target, …)`.
    Upload-Dienst: Ziel-Byte nach den Flags im Beginn-Befehl, neuer Befehl 04 <ziel> = zurücksetzen, Status-Feld
    `target`. `main.c`: `play_boot_sprite()` (einmal durch, Taste überspringt, beim Aufwecken gehaltene Taste zählt
    erst nach dem Loslassen) statt `play_splash`; `disp_charging()` spielt das Ladebild in Spalten 16–43 neben der
    blinkenden Akkuanzeige (10-ms-Takt). Host-Test `--sprite` in `run_store_sim.sh`
    (Nutzerentscheidung: Akku links + Bild, Startbild einmal durch)
34. Eingebaute Standardbilder statt FOSSASIA (`src/res/default_sprites.c/.h`, erzeugt von
    `tools/make_default_sprites.py`, Vorschau `vorschau/default_sprites.gif`): Ladebild = Crewmate aus
    `~/Downloads/among-us-1353471071.gif` in der Studio-Umrechnung des Nutzers (Ganz, Schwelle 50 %, invertiert,
    11×11, 4 × 100 ms) mittig in Spalten 16–43; Startbild = derselbe Crewmate hüpft einmal von links nach rechts
    (56 Bilder à 30 ms). Eigene Bilder im Speicher haben Vorrang (`open_sprite()` in `main.c`). Das alte
    Config-Startbild (`play_splash`, per ngctrl setzbar) läuft nur noch, wenn das Startbild nicht lesbar ist,
    das FOSSASIA-Ladelogo ebenso

35. `main.c`: LIFE steht unter GAMES an erster Stelle (Nutzerwunsch, 18.10.)

**Wichtig:** Die Firmware läuft im RISC-V-**User-Modus** (Startup setzt MPP nicht). Privilegierte CSRs wie `mstatus` sind
dort verboten (illegal instruction). Interrupts deshalb über `PFIC->IRER` abschalten

## Hardware und Chip
- Platine **`B1144C_260404`**: USB-C, 2 Tasten, RESET-Taster innen (nur Soft-Reset), Akku 280 mAh **fest verlötet**
- **CH582M**, Bootloader BTVER 02.40, UID 84-AC-AF-64-7F-9C-B2-AD. Config-Register `…4f3f0f45`: Boot-Pin PB22, RESET-Pin aktiv,
  Debug aus, Leseschutz an (`wchisp config reset` wirkt offenbar nicht, für das Flashen egal)
- Pins: KEY1 = PA1 (active-low), KEY2 = PB22 (active-low, Boot-Pin), Ladestatus PA0 (low = lädt), Akku-ADC PA5,
  LED-Charlieplexing siehe `src/leddrv.c` (Port A: PA4, PA10, PA11, PA12, PA15)
- Werkzeuge: `~/led-badge/tools/wchisp-macos-arm64/wchisp` (v0.3.0), xPack-GCC 15.2.0 unter `~/led-badge/tools/`
- Offizieller Build aus Branch `bin` (Mai 2026, `firmware/build/official-usbc/`): Display bleibt schwarz, nicht weiter untersucht
- Relevante Upstream-Issues/PRs: #152 (kein USB), #190/#198 (BLE-Auth), #193 (T-Pin), #203/#204 (OFF), #117 (Laden/
  Aufwecken), #65 (RESET-Taster ist nur Soft-Reset, ISP nur nach Power-on → C3-Trick)

## Projekt-Kontext `~/led-badge`
- Python-venv `.venv` (Python 3.14: hidapi, bleak, pillow). `uv`, Homebrew und ffmpeg sind installiert
- `badge.py` (Header/Protokoll, USB/BLE senden, Tempo-Modell), `video.py`, Badge Studio (`gui.py`, `gui/`,
  Start per `Badge Studio.command`), alte OEM-Werkzeuge in `legacy/`. Die Grenzen der OEM-Firmware stehen in der README (42 Frames/Nachricht,
  8 Nachrichten, Takt 88 ms × 18/12/9/7/5/3/2/1)
- Neu für die Open-Source-Firmware: `tools/anim_upload.py` (Paket bauen, BLE-Upload mit Fortsetzen, `--status`,
  auch als Modul für `gui.py`/`video.py`/`badge.py`), `tools/anim_codec.py` (Video → .anim), `tools/codec_study.py`
  (Kompressionsvergleich), `tools/ble_bulktest.py` (alter Durchsatztest, nur mit FLASHTEST-Build),
  `tools/ble_legacy_diag.py` (alten Upload paketweise mit Zeiten protokollieren), `tools/hosttest/` (Host-Tests),
  `anim/*.anim` (Bad Apple, `test_ball.anim`), Quellvideo `BadApple.mp4` (480×360, 30 FPS, 6572 Frames)
- Badge Studio „Medien“: Dateiliste aus Downloads gruppiert in Videos/GIFs und Bilder (`IMAGE_EXT` in `gui.py` und
  `gui/app.js`). Bilder werden mit 352 px Arbeitsbreite als 1 Frame geladen (`image: true`), Zeitleiste und „Zeit“
  sind dann ausgeblendet (`data-moving`), gesendet wird 1 Frame à 1 s. Im Browser getestet, Senden noch nicht.
  Ziel-Auswahl im Senden-Bereich (Animation / Startbild / Ladebild, `TARGET` in `gui/app.js`, `/api/clear`):
  beim Ladebild ist der nutzbare Bereich 28×11 rechts (`area()`), Vorschau zeigt die Akkuanzeige. Ein einzelnes
  Bild als Startbild steht 1,5 s. CLI: `anim_upload.py --target boot|charge`, `--clear boot|charge`
- Badge Studio „Text“ (18.10.): Effekte wie die Badge-Magic-App: 9 Animationen (Links … Laser, Werte wie
  `LEGACY_GET_ANIMATION`), Tempo 1–8, Invertieren (invertiert die Textspalten wie die App), Blinken, Laufrahmen.
  `appFrames()` in `gui/app.js` ist ein Port von `animation.c` + `lconv_next()`, gegen den C-Code bildgenau
  geprüft (396 Fälle, 91.089 Bilder). `/api/text` liefert dafür volle 8-px-Spalten. Senden noch nicht am Badge getestet
- `badge.py`: `--anim` leitet an `anim_upload` weiter, `OS_TICK_MS`/`OS_ANIM_FRAME_MS` = Tempo-Modell der
  Open-Source-Firmware
