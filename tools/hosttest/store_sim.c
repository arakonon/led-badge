/* Host-Test fuer den Animationsspeicher (firmware/src/store.c) mit simuliertem
 * Code-Flash. Der Simulator meldet doppelt beschriebene Woerter (ohne Loeschen
 * dazwischen), falsche Ausrichtung und Zugriffe ausserhalb des Bereichs.
 *
 *   tools/hosttest/run_store_sim.sh   (baut und startet mit allen Testdaten)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "CH58xBLE_LIB.h"
#include "ISP583.h"
#include "store.h"
#include "anim.h"
#include "legacyconv.h"

#define FBASE 0x30000
#define FSIZE 0x40000

uint8_t sim_flash[FSIZE];
static uint8_t written[FSIZE / 4];
static uint8_t eeprom[0x8000];
static int flash_errors, erases;

static int check(int cond, const char *msg)
{
	if (!cond) {
		printf("  FEHLER: %s\n", msg);
		flash_errors++;
	}
	return cond;
}

uint32_t FLASH_ROM_ERASE(uint32_t addr, uint32_t len)
{
	if (!check(addr >= FBASE && addr + len <= FBASE + FSIZE && addr % 4096 == 0
			&& len == 4096, "Loeschen ausserhalb/unausgerichtet"))
		return 1;
	memset(sim_flash + (addr - FBASE), 0xFF, len);
	memset(written + (addr - FBASE) / 4, 0, len / 4);
	erases++;
	return 0;
}

uint32_t FLASH_ROM_WRITE(uint32_t addr, void *buf, uint32_t len)
{
	if (!check(addr >= FBASE && addr + len <= FBASE + FSIZE && addr % 4 == 0
			&& len % 4 == 0 && ((uintptr_t)buf & 3) == 0,
			"Schreiben ausserhalb/unausgerichtet"))
		return 1;
	for (uint32_t i = 0; i < len; i += 4) {
		uint32_t w = (addr - FBASE + i) / 4;
		if (written[w]) {
			printf("  FEHLER: Wort 0x%05X doppelt beschrieben\n", addr + i);
			flash_errors++;
		}
		written[w] = 1;
	}
	memcpy(sim_flash + (addr - FBASE), buf, len);
	return 0;
}

uint32_t EEPROM_READ(uint32_t addr, void *buf, uint32_t len)
{
	memcpy(buf, eeprom + addr, len);
	return 0;
}
uint32_t EEPROM_ERASE(uint32_t addr, uint32_t len) { return 0; }
uint32_t EEPROM_WRITE(uint32_t addr, void *buf, uint32_t len) { return 0; }

/* ---- TMOS ---- */
static tmosTaskFn task_fn;
static uint16_t pending;
tmosTaskID TMOS_ProcessEventRegister(tmosTaskFn fn) { task_fn = fn; return 1; }
uint8_t tmos_set_event(tmosTaskID id, uint16_t ev) { pending |= ev; return 0; }
uint8_t *tmos_msg_receive(tmosTaskID id) { return NULL; }
uint8_t tmos_msg_deallocate(uint8_t *msg) { return 0; }
uint32_t TMOS_GetSystemClock(void) { return 0; }
uint8_t tmos_start_task(tmosTaskID id, uint16_t ev, uint32_t t) { pending |= ev; return 0; }

static int run_tasks(void)
{
	int n = 0;
	while (pending && n < 1000000) {
		uint16_t e = pending;
		pending = 0;
		for (int b = 0; b < 16; b++)
			if (e & (1 << b))
				pending |= task_fn(1, 1 << b);
		n++;
	}
	return n;
}

uint16_t ble_conn_mtu(void) { return 247; }
uint16_t ble_conn_interval(void) { return 12; }
void ble_request_fast_conn(void) {}

static int events[8];
void store_event(int ev) { events[ev]++; }

/* ---- Hilfen ---- */

static uint8_t *read_file(const char *path, uint32_t *len)
{
	FILE *f = fopen(path, "rb");
	if (!f) {
		perror(path);
		exit(1);
	}
	fseek(f, 0, SEEK_END);
	*len = ftell(f);
	fseek(f, 0, SEEK_SET);
	uint8_t *p = malloc(*len);
	fread(p, 1, *len, f);
	fclose(f);
	return p;
}

static void garbage_flash(void)
{
	memset(sim_flash, 0xA5, sizeof(sim_flash));
	memset(written, 1, sizeof(written)); // gilt als beschrieben bis geloescht
}

static int fails;
#define EXPECT(c, ...) do { if (!(c)) { printf("  FEHLER: "); printf(__VA_ARGS__); \
	printf("\n"); fails++; } } while (0)

static FILE *preview;

/* Alte Daten umwandeln und jeden Eintrag gegen lconv vergleichen */
static void test_legacy(const char *path)
{
	uint32_t n;
	uint8_t *img = read_file(path, &n);
	memcpy(eeprom, img, n < sizeof(eeprom) ? n : sizeof(eeprom));
	free(img);
	garbage_flash();
	flash_errors = 0;

	int msgs = lconv_count();
	store_init();
	int count = store_count();
	printf("%s: %d Nachrichten -> %d Eintraege\n", path, msgs, count);
	EXPECT(count == msgs, "Anzahl %d statt %d", count, msgs);

	uint32_t total = 0;
	int item = 0;
	for (int m = 0; m < 8 && item < count; m++) {
		lconv_t lc;
		if (lconv_open(&lc, m))
			continue;
		const uint8_t *data;
		uint32_t len;
		uint16_t rep;
		static anim_t a;
		EXPECT(store_item(item, &data, &len, &rep) == 0, "store_item %d", item);
		char name[STORE_NAME_LEN + 1];
		EXPECT(store_name(item, name) == 0, "Name im alten Format: %s", name);
		EXPECT(anim_open(&a, data, len) == 0, "anim_open %d", item);
		uint32_t cycle = 0, bad = 0;
		uint16_t ref[LED_COLS], got[LED_COLS];
		int more = 1;
		while (more && cycle < 200000) {
			more = lconv_next(&lc, ref);
			if (cycle < a.frames) {
				// Die Anzeige nutzt nur die Zeilen 0..10, die Effekte setzen
				// teils hoehere Bits (z. B. Vorhang mit 0xFFFF)
				for (int x = 0; x < LED_COLS; x++)
					ref[x] &= (1 << LED_ROWS) - 1;
				if (anim_next(&a, got) || memcmp(ref, got, sizeof(ref)))
					bad++;
				if (preview && cycle < 600) {
					fwrite(&item, 1, 1, preview);
					fwrite(got, 1, sizeof(got), preview);
				}
			}
			cycle++;
		}
		total += len;
		printf("  Nachricht %d: Modus %02X%s%s, Takt %u ms, Bild alle %u ms, Durchlauf %u Bilder,"
			" gespeichert %u Bilder (%.1f s), %u B (%.1f B/Bild)\n", m, lc.bm->modes,
			lc.is_flash ? " blinkt" : "", lc.is_marquee ? " Lauflicht" : "",
			lc.tick_ms, lc.base_ms, cycle, a.frames, a.frames * a.frame_us / 1e6, len,
			(double)len / a.frames);
		EXPECT(a.frame_us == lc.base_ms * 1000, "Bilddauer");
		EXPECT(rep * a.frames * a.frame_us >= 3000000 && (rep == 1 || (rep - 1) * a.frames * a.frame_us < 3000000),
			"Wiederholungen %u bei %.2f s", rep, a.frames * a.frame_us / 1e6);
		printf("    %u x in der Abfolge\n", rep);
		EXPECT(bad == 0, "%u Bilder weichen ab", bad);
		EXPECT(a.frames == cycle || total > STORE_CAP - 4096,
			"Durchlauf gekuerzt ohne Platzmangel (%u von %u)", a.frames, cycle);
		lconv_close(&lc);
		item++;
	}
	printf("  zusammen %u B, %d Block-Loeschungen\n", total, erases);
	EXPECT(flash_errors == 0, "%d Flash-Fehler", flash_errors);
	erases = 0;
}

static void send_all(const uint8_t *b, uint32_t len, uint32_t from, uint32_t upto)
{
	uint32_t off = from;
	while (off < upto) {
		uint32_t k = 1 + rand() % 244;
		if (k > upto - off)
			k = upto - off;
		uint8_t r = store_up_data(off, b + off, k);
		EXPECT(r == UP_OK, "store_up_data bei %u: %u", off, r);
		if (r)
			return;
		off += k;
	}
}

static void test_upload(const char *path)
{
	uint32_t len;
	uint8_t *b = read_file(path, &len);
	uint32_t crc = crc32_update(0, b, len);
	store_status_t st;
	garbage_flash();
	flash_errors = 0;
	memset(events, 0, sizeof(events));
	printf("%s: Upload %u B, CRC %08X\n", path, len, crc);

	EXPECT(store_up_begin(STORE_ANIM, len, crc) == UP_OK, "begin");
	EXPECT(store_count() == 0, "Speicher waehrend des Uploads nicht leer");
	uint32_t cut = len * 2 / 5;
	send_all(b, len, 0, cut);
	// Verbindung weg, neu verbinden: gleicher Beginn setzt fort
	EXPECT(store_up_begin(STORE_ANIM, len, crc) == UP_OK, "begin (Fortsetzen)");
	store_up_status(&st);
	EXPECT(st.state == UP_RX && st.received == cut, "Fortsetzen bei %u statt %u", st.received, cut);
	// Paket mit Luecke wird verworfen
	EXPECT(store_up_data(cut + 10, b + cut + 10, 20) == UP_ERR_STATE, "Luecke angenommen");
	store_up_status(&st);
	EXPECT(st.received == cut, "Luecke hat received veraendert");
	EXPECT(store_up_end() == UP_ERR_STATE, "Ende vor allen Daten angenommen");
	send_all(b, len, cut, len);
	EXPECT(store_up_end() == UP_OK, "end");
	int steps = run_tasks();
	store_up_status(&st);
	EXPECT(st.state == UP_DONE, "Zustand %u, Fehler %u", st.state, st.err);
	EXPECT(events[STORE_EV_UP_BEGIN] == 1 && events[STORE_EV_UP_DONE] == 1, "Ereignisse");
	int count = store_count();
	printf("  fertig nach %d Task-Schritten, %d Eintraege\n", steps, count);
	EXPECT(count > 0, "keine Eintraege");
	EXPECT(memcmp(STORE_PTR(STORE_PAYLOAD), b, len) == 0, "Flash-Inhalt weicht ab");
	EXPECT(st.stored == crc, "stored %08X statt %08X", st.stored, crc);
	for (int i = 0; i < count; i++) {
		const uint8_t *data;
		uint32_t n;
		uint16_t rep;
		static anim_t a;
		uint16_t fr[ANIM_W];
		store_item(i, &data, &n, &rep);
		EXPECT(anim_open(&a, data, n) == 0, "Eintrag %d", i);
		uint32_t errs = 0;
		for (uint32_t k = 0; k < a.frames; k++)
			errs += anim_next(&a, fr) != 0;
		// Paket-Version 2: Namen hinter den Eintraegen, 16 Zeichen ohne Abschluss
		char name[STORE_NAME_LEN + 1];
		const char *raw = (const char *)b + 8 + count * 12 + i * STORE_NAME_LEN;
		int nl = store_name(i, name);
		printf("  Eintrag %d \"%s\": %u Frames, %u B, %ux, Decoder-Fehler %u\n", i, name, a.frames, n, rep, errs);
		EXPECT(errs == 0, "Decoder-Fehler");
		EXPECT(b[4] != 2 || (nl == (int)strnlen(raw, STORE_NAME_LEN) && !memcmp(name, raw, nl) && !name[nl]),
			"Name \"%s\"", name);
	}
	// Gleicher Upload noch mal: Badge meldet "schon fertig"
	EXPECT(store_up_begin(STORE_ANIM, len, crc) == UP_OK, "begin nach Abschluss");
	store_up_status(&st);
	EXPECT(st.state == UP_DONE && store_count() == count, "Abschluss ging verloren");

	// Falsche CRC
	EXPECT(store_up_begin(STORE_ANIM, len, crc ^ 1) == UP_OK, "begin falsche CRC");
	send_all(b, len, 0, len);
	store_up_end();
	run_tasks();
	store_up_status(&st);
	EXPECT(st.state == UP_ERROR && st.err == UP_ERR_CRC, "falsche CRC: Zustand %u/%u", st.state, st.err);
	EXPECT(store_count() == 0, "nach CRC-Fehler nicht leer");
	EXPECT(st.stored == 0, "nach CRC-Fehler stored %08X", st.stored);

	// Kaputtes Inhaltsverzeichnis mit passender CRC
	uint8_t *c = malloc(len);
	memcpy(c, b, len);
	c[0] ^= 0xFF;
	EXPECT(store_up_begin(STORE_ANIM, len, crc32_update(0, c, len)) == UP_OK, "begin kaputt");
	send_all(c, len, 0, len);
	store_up_end();
	run_tasks();
	store_up_status(&st);
	EXPECT(st.state == UP_ERROR && st.err == UP_ERR_BUNDLE, "kaputtes Paket: %u/%u", st.state, st.err);
	free(c);

	// Zu gross
	EXPECT(store_up_begin(STORE_ANIM, STORE_CAP + 1, 0) == UP_ERR_SIZE, "zu gross angenommen");

	// Umwandlung alter Daten waehrend eines Uploads: Umwandlung gewinnt
	EXPECT(store_up_begin(STORE_ANIM, len, crc) == UP_OK, "begin vor Umwandlung");
	send_all(b, len, 0, len / 2);
	store_convert_legacy();
	EXPECT(store_up_begin(STORE_ANIM, len, crc) == UP_ERR_BUSY, "Upload waehrend Umwandlung angenommen");
	run_tasks();
	store_up_status(&st);
	EXPECT(st.state == UP_IDLE && store_count() == lconv_count(), "nach Umwandlung: %u, %d",
		st.state, store_count());

	// und danach wieder ein vollstaendiger Upload
	EXPECT(store_up_begin(STORE_ANIM, len, crc) == UP_OK, "begin danach");
	send_all(b, len, 0, len);
	store_up_end();
	run_tasks();
	store_up_status(&st);
	EXPECT(st.state == UP_DONE && store_count() == count, "Upload nach Umwandlung");
	EXPECT(flash_errors == 0, "%d Flash-Fehler", flash_errors);
	free(b);
}

// Start-/Ladebild: eigene Bereiche, der Animationsspeicher bleibt unberuehrt
static void test_sprite(const char *anim_bndl, const char *sprite_bndl)
{
	uint32_t len, slen;
	uint8_t *b = read_file(anim_bndl, &len), *sp = read_file(sprite_bndl, &slen);
	uint32_t crc = crc32_update(0, b, len), scrc = crc32_update(0, sp, slen);
	const uint8_t *data;
	uint32_t n;
	store_status_t st;
	garbage_flash();
	flash_errors = 0;
	printf("%s: Start-/Ladebild %u B\n", sprite_bndl, slen);

	EXPECT(store_sprite(STORE_BOOT, &data, &n) != 0, "Startbild in Muell-Flash gefunden");
	store_up_begin(STORE_BOOT, slen, 0); // Upload-Zustand des vorigen Tests verwerfen
	EXPECT(store_up_begin(STORE_ANIM, len, crc) == UP_OK, "begin Animationen");
	send_all(b, len, 0, len);
	store_up_end();
	run_tasks();
	int count = store_count();
	EXPECT(count > 0, "Animationen fehlen");

	for (int t = STORE_BOOT; t <= STORE_CHARGE; t++) {
		// gleiche Laenge/CRC, anderes Ziel: kein Fortsetzen, sondern neuer Upload
		EXPECT(store_up_begin(t, slen, scrc) == UP_OK, "begin Ziel %d", t);
		store_up_status(&st);
		EXPECT(st.target == t && st.received == 0, "Ziel %d: target %u, received %u", t, st.target, st.received);
		send_all(sp, slen, 0, slen);
		EXPECT(store_up_end() == UP_OK, "end Ziel %d", t);
		run_tasks();
		store_up_status(&st);
		EXPECT(st.state == UP_DONE, "Ziel %d: Zustand %u, Fehler %u", t, st.state, st.err);
		EXPECT(store_sprite(t, &data, &n) == 0, "Ziel %d nicht lesbar", t);
		static anim_t a;
		EXPECT(anim_open(&a, data, n) == 0, "Ziel %d: kein ANIM", t);
		EXPECT(store_count() == count, "Animationen nach Ziel %d: %d statt %d", t, store_count(), count);
	}
	EXPECT(memcmp(STORE_PTR(STORE_PAYLOAD), b, len) == 0, "Animationen ueberschrieben");
	EXPECT(store_up_begin(STORE_BOOT, SPRITE_CAP + 1, 0) == UP_ERR_SIZE, "zu grosses Startbild angenommen");
	EXPECT(store_up_begin(STORE_TARGETS, slen, scrc) != UP_OK, "unbekanntes Ziel angenommen");
	store_up_status(&st);

	EXPECT(store_clear(STORE_BOOT) == UP_OK, "clear");
	EXPECT(store_sprite(STORE_BOOT, &data, &n) != 0, "Startbild nach clear noch da");
	EXPECT(store_sprite(STORE_CHARGE, &data, &n) == 0, "Ladebild nach clear Startbild weg");
	EXPECT(store_clear(STORE_ANIM) != UP_OK, "clear Animationen angenommen");
	EXPECT(store_count() == count, "Animationen nach clear");
	// neuer Animations-Upload laesst die Bilder stehen
	EXPECT(store_up_begin(STORE_ANIM, len, crc ^ 1) == UP_OK, "begin Animationen 2");
	send_all(b, len, 0, len);
	store_up_end();
	run_tasks();
	EXPECT(store_sprite(STORE_CHARGE, &data, &n) == 0, "Ladebild nach Animations-Upload weg");
	EXPECT(flash_errors == 0, "%d Flash-Fehler", flash_errors);
	free(b);
	free(sp);
}

int main(int argc, char **argv)
{
	srand(42);
	store_task_init();
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--preview") && i + 1 < argc) {
			preview = fopen(argv[++i], "wb");
		} else if (!strcmp(argv[i], "--legacy") && i + 1 < argc) {
			test_legacy(argv[++i]);
			if (preview) {
				fclose(preview);
				preview = NULL;
			}
		} else if (!strcmp(argv[i], "--upload") && i + 1 < argc) {
			test_upload(argv[++i]);
		} else if (!strcmp(argv[i], "--sprite") && i + 2 < argc) {
			test_sprite(argv[i + 1], argv[i + 2]);
			i += 2;
		}
	}
	puts(fails ? "FEHLER" : "ALLES OK");
	return fails != 0;
}
