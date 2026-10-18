/* Neu fuer led-badge, Apache-2.0 wie die uebrige Firmware (siehe docs/firmware.md) */
#ifndef __STORE_H__
#define __STORE_H__

/* Animationsspeicher im freien Code-Flash (0x30000-0x6BFFF, 240 KB), dahinter
 * je 8 KB fuer ein eigenes Start- und Ladebild (0x6C000, 0x6E000).
 * Alle drei Bereiche haben denselben Aufbau (unten), Start- und Ladebild
 * nutzen nur den ersten Eintrag ihres Pakets.
 * Firmware-Updates per wchisp loeschen nur die Sektoren der Firmware, der
 * Bereich bleibt also erhalten. Der Linker prueft, dass die Firmware unter
 * STORE_BASE bleibt (Link.ld).
 *
 * Aufbau (Zahlen little endian):
 *   STORE_BASE + 0    Abschluss-Eintrag (16 B), wird als Letztes geschrieben:
 *                       0  4  "ASTO"
 *                       4  2  Version (1)
 *                       6  2  Groesse dieses Eintrags (16)
 *                       8  4  Laenge der Nutzdaten
 *                       12 4  CRC32 der Nutzdaten (wie zlib.crc32)
 *   STORE_BASE + 256  Nutzdaten = Paket mit Inhaltsverzeichnis:
 *                       0  4  "BNDL"
 *                       4  2  Version (1 oder 2)
 *                       6  2  Anzahl n (1..STORE_MAX_ITEMS)
 *                       8  12*n Eintraege: Offset (u32, ab Paketanfang),
 *                             Laenge (u32), Wiederholungen (u16, 0 = 1),
 *                             Flags (u16, frei)
 *                       nur Version 2: dahinter 16*n Namen (ASCII, mit 0
 *                             aufgefuellt, ohne Abschluss bei 16 Zeichen)
 *                       Jeder Eintrag zeigt auf eine Animation "ANIM v1"
 *                       (src/anim.h, tools/anim_codec.py).
 *
 * Solange der Abschluss-Eintrag fehlt (geloeschter Block 0), gilt der
 * Speicher als leer. Ein abgebrochener Upload hinterlaesst also nie halbe
 * Daten, die abgespielt wuerden. */

#include <stdint.h>

#define STORE_BASE       0x30000
#define STORE_END        0x6C000   // danach Start- und Ladebild
#define SPRITE_SIZE      0x2000
#define SPRITE_END       0x70000   // FLASH_ROM_MAX_SIZE, danach DataFlash
#ifndef STORE_PTR
#define STORE_PTR(addr)  ((const uint8_t *)(addr)) // Host-Test: Flash im RAM
#endif
#define STORE_PAYLOAD    (STORE_BASE + 256)
#define STORE_CAP        (STORE_END - STORE_PAYLOAD)
#define SPRITE_CAP       (SPRITE_SIZE - 256)
#define STORE_MAX_ITEMS  32
#define STORE_NAME_LEN   16

// Ziel eines Uploads
enum {
	STORE_ANIM = 0,  // Animationen (ANIMATION im Menue)
	STORE_BOOT,      // Startbild, laeuft einmal beim Einschalten
	STORE_CHARGE,    // Ladebild, Spalten 16-43 neben der Akkuanzeige
	STORE_TARGETS,
};

// Zustand des Uploads (BLE-Dienst 0xF070, src/ble/profile/upload.c)
enum {
	UP_IDLE = 0,
	UP_RX,       // empfaengt
	UP_VERIFY,   // alles da, CRC wird geprueft
	UP_DONE,     // abgeschlossen, Speicher gueltig
	UP_ERROR,
};

enum {
	UP_OK = 0,
	UP_ERR_SIZE,     // zu gross oder 0
	UP_ERR_FLASH,    // Loeschen/Schreiben fehlgeschlagen
	UP_ERR_CRC,      // CRC stimmt nicht
	UP_ERR_BUNDLE,   // Inhaltsverzeichnis ungueltig
	UP_ERR_BUSY,     // Umwandlung der alten Daten laeuft gerade
	UP_ERR_AUTH,     // PIN fehlt (SECURITY an)
	UP_ERR_STATE,    // Befehl passt nicht zum Zustand
};

// Benachrichtigungen an main.c
enum {
	STORE_EV_UP_BEGIN,
	STORE_EV_UP_DONE,
	STORE_EV_UP_ERROR,
	STORE_EV_CONV_DONE,
};
void store_event(int ev);

typedef struct {
	uint8_t proto;      // Protokollversion (2, ab da Namen und stored)
	uint8_t state;      // UP_*
	uint8_t err;        // UP_ERR_*
	uint8_t busy;       // 1 = Umwandlung der alten Daten laeuft
	uint32_t received;  // so viele Bytes sind angekommen (Fortsetzen ab hier)
	uint32_t total;
	uint32_t capacity;  // STORE_CAP
	uint32_t crc;       // erwartete CRC32 des laufenden Uploads
	uint16_t mtu;
	uint16_t interval;  // Verbindungsintervall in 1,25 ms
	uint8_t last;       // Ergebnis des letzten Befehls (UP_OK/UP_ERR_*)
	uint8_t target;     // Ziel des laufenden/letzten Uploads (STORE_*)
	uint32_t stored;    // ab proto 2: CRC32 der gespeicherten Animationen, 0 = keine
} __attribute__((packed)) store_status_t;

void store_init(void);       // beim Start, vor TMOS: wandelt ggf. alte Daten um
void store_task_init(void);  // nach TMOS-Start

// Inhaltsverzeichnis, 0 = nichts Gueltiges gespeichert
int store_count(void);
int store_item(int i, const uint8_t **data, uint32_t *len, uint16_t *repeat);
// Name des Eintrags (nur Paket-Version 2) nach buf (STORE_NAME_LEN + 1 B),
// Laenge, 0 = keiner
int store_name(int i, char *buf);
int store_busy(void);        // es wird gerade geschrieben

// eigenes Start-/Ladebild (STORE_BOOT/STORE_CHARGE), 0 = vorhanden
int store_sprite(int target, const uint8_t **data, uint32_t *len);

// Upload, Aufruf aus dem GATT-Callback
uint8_t store_up_begin(uint8_t target, uint32_t total, uint32_t crc);
uint8_t store_clear(uint8_t target);  // Start-/Ladebild entfernen (Standard)
uint8_t store_up_data(uint32_t off, const uint8_t *p, uint32_t n);
uint8_t store_up_end(void);
void store_up_status(store_status_t *s);

// Alte Daten (Texte/Bitmaps im DataFlash) ins neue Format umwandeln.
// Macht den Speicher sofort ungueltig, der Rest laeuft im Hintergrund.
void store_convert_legacy(void);
int store_conv_progress(void);  // 0..100

uint32_t crc32_update(uint32_t crc, const uint8_t *p, uint32_t n);

#endif /* __STORE_H__ */
