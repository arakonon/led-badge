#include <string.h>

#include "CH58x_common.h"
#include "CH58xBLE_LIB.h"
#include "ISP583.h"

#include "store.h"
#include "anim.h"
#include "legacyconv.h"
#include "ble/setup.h"

#define BLOCK  EEPROM_BLOCK_SIZE  // 4 KB, kleinste Loescheinheit im Code-Flash
#define PAGE   EEPROM_PAGE_SIZE   // 256 B, Schreibeinheit

// Je Aufruf hoechstens so viele Einzelbilder bzw. so viel Zeit: TMOS darf
// nicht lange stehen, schon 0,1 s am Stueck trennten im Test die Verbindung
#define CONV_STEP_FRAMES  64
#define CONV_STEP_TICKS   8       // 8 x 625 us = 5 ms
#define CONV_PAUSE_TICKS  2       // Luft fuer den BLE-Stack zwischen den Schritten
#define CONV_MIN_MS       3000    // kurze Nachrichten so oft wiederholen
#define CONV_MAX_FRAMES   100000  // Obergrenze je Nachricht
#define CRC_STEP          BLOCK

#define EVT_CONV    (1 << 0)
#define EVT_VERIFY  (1 << 1)

typedef struct {
	char magic[4];
	uint16_t version, hsize;
	uint32_t len, crc;
} commit_t;

typedef struct {
	char magic[4];
	uint16_t version, count;
} bundle_t;

typedef struct {
	uint32_t offset, length;
	uint16_t repeat, flags;
} __attribute__((packed)) item_t;

static tmosTaskID taskid = INVALID_TASK_ID;
static uint16_t step_max; // Diagnose: wie lange TMOS hoechstens stand
uint16_t store_diag_rx_done;

uint32_t crc32_update(uint32_t crc, const uint8_t *p, uint32_t n)
{
	static const uint32_t t[16] = {
		0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC,
		0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
		0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C,
		0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C,
	};
	crc = ~crc;
	while (n--) {
		crc ^= *p++;
		crc = (crc >> 4) ^ t[crc & 15];
		crc = (crc >> 4) ^ t[crc & 15];
	}
	return ~crc;
}

/* ---- Inhaltsverzeichnis lesen ---- */

static int dir_count(const uint8_t *p, uint32_t len)
{
	bundle_t b;
	if (len < sizeof(b))
		return 0;
	memcpy(&b, p, sizeof(b));
	if (memcmp(b.magic, "BNDL", 4) || b.version != 1 || b.count == 0
			|| b.count > STORE_MAX_ITEMS
			|| sizeof(b) + b.count * sizeof(item_t) > len)
		return 0;
	for (int i = 0; i < b.count; i++) {
		item_t it;
		memcpy(&it, p + sizeof(b) + i * sizeof(item_t), sizeof(it));
		if (it.offset > len || it.length > len - it.offset
				|| it.length < ANIM_HEADER_SIZE)
			return 0;
		static anim_t a; // zu gross fuer den Stack der GATT-Callbacks
		if (anim_open(&a, p + it.offset, it.length))
			return 0;
	}
	return b.count;
}

static const commit_t *commit(void)
{
	return (const commit_t *)STORE_PTR(STORE_BASE);
}

static int committed_len(void)
{
	const commit_t *c = commit();
	if (memcmp(c->magic, "ASTO", 4) || c->version != 1
			|| c->hsize != sizeof(commit_t) || c->len > STORE_CAP)
		return -1;
	return c->len;
}

/* ---- Schreiben ---- */

static struct {
	uint8_t buf[PAGE] __attribute__((aligned(4)));
	uint32_t fill;     // Bytes in buf
	uint32_t pos;      // Offset von buf[0] in den Nutzdaten
	uint32_t erased;   // bis zu dieser Adresse geloescht
	uint32_t err;
} w;

static uint32_t erase_to(uint32_t end)
{
	while (w.erased < end) {
		uint32_t r = FLASH_ROM_ERASE(w.erased, BLOCK);
		if (r)
			return r;
		w.erased += BLOCK;
	}
	return 0;
}

// Block 0 loeschen (Abschluss-Eintrag weg = Speicher leer), ab start schreiben
static void w_open(uint32_t start)
{
	w.fill = 0;
	w.pos = start;
	w.erased = STORE_BASE;
	w.err = erase_to(STORE_BASE + BLOCK);
}

static void w_flush(void)
{
	if (w.err || !w.fill)
		return;
	uint32_t len = (w.fill + 3) & ~3u;
	memset(w.buf + w.fill, 0xFF, len - w.fill);
	uint32_t a = STORE_PAYLOAD + w.pos;
	w.err = erase_to(a + len);
	if (!w.err)
		w.err = FLASH_ROM_WRITE(a, w.buf, len);
	w.pos += w.fill;
	w.fill = 0;
}

static void w_put(const uint8_t *p, uint32_t n)
{
	while (n && !w.err) {
		uint32_t k = PAGE - w.fill;
		if (k > n)
			k = n;
		memcpy(w.buf + w.fill, p, k);
		w.fill += k;
		p += k;
		n -= k;
		if (w.fill == PAGE)
			w_flush();
	}
}

static void w_putc(void *ctx, uint8_t b)
{
	(void)ctx;
	w_put(&b, 1);
}

static uint32_t w_size(void)
{
	return w.pos + w.fill;
}

static uint32_t write_commit(uint32_t len, uint32_t crc)
{
	commit_t c __attribute__((aligned(4))) = {
		.magic = "ASTO", .version = 1, .hsize = sizeof(commit_t),
		.len = len, .crc = crc,
	};
	return FLASH_ROM_WRITE(STORE_BASE, &c, sizeof(c));
}

/* ---- CRC pruefen und abschliessen ---- */

enum { VF_UPLOAD = 1, VF_CONV };

static struct {
	uint8_t who;
	uint32_t pos, len, crc;
} vf;

static void upload_finish(void);
static void conv_finish(void);

static void verify_start(int who, uint32_t len)
{
	vf.who = who;
	vf.pos = 0;
	vf.len = len;
	vf.crc = 0;
}

// 1 = noch nicht fertig
static int verify_step(void)
{
	if (vf.pos < vf.len) {
		uint32_t n = vf.len - vf.pos;
		if (n > CRC_STEP)
			n = CRC_STEP;
		vf.crc = crc32_update(vf.crc,
				STORE_PTR(STORE_PAYLOAD + vf.pos), n);
		vf.pos += n;
		return 1;
	}
	int who = vf.who;
	vf.who = 0;
	if (who == VF_UPLOAD)
		upload_finish();
	else if (who == VF_CONV)
		conv_finish();
	return 0;
}

/* ---- Upload ---- */

static struct {
	uint8_t state, err;
	uint32_t total, crc, received;
} up;

static struct {
	uint8_t active;
	uint8_t msg;      // naechste alte Nachricht (0..8)
	uint8_t open;     // lc ist geoeffnet
	uint8_t writing;  // 0 = Probelauf (Groesse), 1 = Schreiben
	uint8_t n;        // fertige Eintraege
	uint8_t total;    // alte Nachrichten insgesamt
	uint8_t done;     // davon bearbeitet
	item_t items[8];
	uint32_t frames;  // so viele Einzelbilder passen und werden geschrieben
	lconv_t lc;
	anim_enc_t enc;
} cv;

static void up_fail(uint8_t err)
{
	up.state = UP_ERROR;
	up.err = err;
	store_event(STORE_EV_UP_ERROR);
}

uint8_t store_up_begin(uint32_t total, uint32_t crc)
{
	if (cv.active || up.state == UP_VERIFY)
		return UP_ERR_BUSY;
	// Gleicher Upload wie zuletzt: fortsetzen bzw. ist schon fertig
	if ((up.state == UP_RX || up.state == UP_DONE)
			&& up.total == total && up.crc == crc)
		return UP_OK;

	memset(&up, 0, sizeof(up));
	up.total = total;
	up.crc = crc;
	if (total < sizeof(bundle_t) || total > STORE_CAP) {
		up_fail(UP_ERR_SIZE);
		return UP_ERR_SIZE;
	}
	w_open(0);
	if (w.err) {
		up_fail(UP_ERR_FLASH);
		return UP_ERR_FLASH;
	}
	up.state = UP_RX;
	store_event(STORE_EV_UP_BEGIN);
	return UP_OK;
}

uint8_t store_up_data(uint32_t off, const uint8_t *p, uint32_t n)
{
	if (up.state != UP_RX)
		return UP_ERR_STATE;
	if (off != up.received)
		return UP_ERR_STATE; // Luecke, der Mac sendet ab up.received neu
	if (n > up.total - up.received) {
		up_fail(UP_ERR_SIZE);
		return UP_ERR_SIZE;
	}
	w_put(p, n);
	if (w.err) {
		up_fail(UP_ERR_FLASH);
		return UP_ERR_FLASH;
	}
	up.received += n;
	return UP_OK;
}

uint8_t store_up_end(void)
{
	if (up.state == UP_DONE || up.state == UP_VERIFY)
		return UP_OK;
	if (up.state != UP_RX || up.received != up.total)
		return UP_ERR_STATE;
	w_flush();
	if (w.err) {
		up_fail(UP_ERR_FLASH);
		return UP_ERR_FLASH;
	}
	up.state = UP_VERIFY;
	verify_start(VF_UPLOAD, up.total);
	tmos_set_event(taskid, EVT_VERIFY);
	return UP_OK;
}

static void upload_finish(void)
{
	if (vf.crc != up.crc) {
		up_fail(UP_ERR_CRC);
		return;
	}
	if (!dir_count(STORE_PTR(STORE_PAYLOAD), up.total)) {
		up_fail(UP_ERR_BUNDLE);
		return;
	}
	if (write_commit(up.total, vf.crc)) {
		up_fail(UP_ERR_FLASH);
		return;
	}
	up.state = UP_DONE;
	store_event(STORE_EV_UP_DONE);
}

void store_up_status(store_status_t *s)
{
	memset(s, 0, sizeof(*s));
	s->proto = 1;
	s->state = up.state;
	s->err = up.err;
	s->busy = cv.active;
	s->received = up.received;
	s->total = up.total;
	s->capacity = STORE_CAP;
	s->crc = up.crc;
	s->mtu = ble_conn_mtu();
	s->interval = ble_conn_interval();
	s->step_max = step_max;
	s->rx_done = store_diag_rx_done;
}

/* ---- Alte Daten umwandeln ---- */

static void conv_begin(void)
{
	memset(&cv, 0, sizeof(cv));
	memset(&up, 0, sizeof(up)); // ein halber Upload ist damit verworfen
	vf.who = 0;
	cv.active = 1;
	cv.total = lconv_count();
	w_open(PAGE); // erste Seite bleibt frei fuers Inhaltsverzeichnis
}

static void conv_close_msg(void)
{
	lconv_close(&cv.lc);
	cv.open = 0;
	cv.writing = 0;
	cv.msg++;
	cv.done++;
}

// 1 = weiter aufrufen, 0 = fertig (verify_start ist dann gesetzt oder nichts zu tun)
static int conv_step(void)
{
	uint16_t fr[LED_COLS];

	if (w.err) {
		lconv_close(&cv.lc);
		cv.active = 0;
		return 0;
	}
	if (!cv.open) {
		while (cv.msg < 8 && lconv_open(&cv.lc, cv.msg))
			cv.msg++; // leer oder kein RAM: weglassen
		if (cv.msg >= 8) {
			if (cv.n == 0) {
				cv.active = 0;
				return 0;
			}
			w_flush();
			uint32_t dir[(sizeof(bundle_t) + 8 * sizeof(item_t)) / 4];
			bundle_t b = { .magic = "BNDL", .version = 1, .count = cv.n };
			memcpy(dir, &b, sizeof(b));
			memcpy((uint8_t *)dir + sizeof(b), cv.items, cv.n * sizeof(item_t));
			uint32_t len = (sizeof(b) + cv.n * sizeof(item_t) + 3) & ~3u;
			if (!w.err)
				w.err = FLASH_ROM_WRITE(STORE_PAYLOAD, dir, len);
			if (w.err) {
				cv.active = 0;
				return 0;
			}
			verify_start(VF_CONV, w_size());
			return 0;
		}
		cv.open = 1;
		cv.writing = 0;
		cv.frames = 0;
		anim_enc_init(&cv.enc, NULL, NULL);
	}

	uint32_t t0 = TMOS_GetSystemClock();
	if (!cv.writing) {
		// Probelauf: wie viele Einzelbilder passen noch in den Speicher?
		uint32_t used = (w_size() + 3) & ~3u;
		uint32_t budget = used + ANIM_HEADER_SIZE < STORE_CAP
				? STORE_CAP - used - ANIM_HEADER_SIZE : 0;
		for (int k = 0; k < CONV_STEP_FRAMES; k++) {
			int more = lconv_next(&cv.lc, fr);
			anim_enc_frame(&cv.enc, fr);
			if (anim_enc_size(&cv.enc) > budget) {
				more = 0;
			} else {
				cv.frames = cv.enc.frames;
			}
			if (!more || cv.enc.frames >= CONV_MAX_FRAMES) {
				if (cv.frames == 0) {
					conv_close_msg();
					return 1;
				}
				// jetzt wirklich schreiben, Eintraege auf 4 B ausrichten
				static const uint8_t ff[3] = { 0xFF, 0xFF, 0xFF };
				w_put(ff, used - w_size());
				uint8_t h[ANIM_HEADER_SIZE];
				anim_header(h, cv.frames, cv.lc.base_ms * 1000);
				cv.items[cv.n].offset = w_size();
				// In der Abfolge mindestens CONV_MIN_MS lang zeigen (alt:
				// eine Seite im Modus Animation stand bei Tempo 8 nur 125 ms)
				uint32_t ms = cv.frames * cv.lc.base_ms;
				uint32_t rep = (CONV_MIN_MS + ms - 1) / ms;
				cv.items[cv.n].repeat = rep > 0xFFFF ? 0xFFFF : rep;
				cv.items[cv.n].flags = 0;
				w_put(h, sizeof(h));
				lconv_rewind(&cv.lc);
				anim_enc_init(&cv.enc, w_putc, NULL);
				cv.writing = 1;
				return 1;
			}
			if (TMOS_GetSystemClock() - t0 >= CONV_STEP_TICKS)
				break;
		}
		return 1;
	}

	for (int k = 0; k < CONV_STEP_FRAMES; k++) {
		if (k && TMOS_GetSystemClock() - t0 >= CONV_STEP_TICKS)
			break;
		if (cv.enc.frames >= cv.frames) {
			anim_enc_finish(&cv.enc);
			cv.items[cv.n].length = w_size() - cv.items[cv.n].offset;
			cv.n++;
			conv_close_msg();
			return 1;
		}
		lconv_next(&cv.lc, fr);
		anim_enc_frame(&cv.enc, fr);
	}
	return 1;
}

static void conv_finish(void)
{
	if (!w.err)
		w.err = write_commit(w_size(), vf.crc);
	cv.active = 0;
	store_event(STORE_EV_CONV_DONE);
}

void store_convert_legacy(void)
{
	conv_begin();
	if (taskid != INVALID_TASK_ID)
		tmos_set_event(taskid, EVT_CONV);
}

int store_conv_progress(void)
{
	if (!cv.active || !cv.total)
		return 100;
	return (2 * cv.done + cv.writing) * 100 / (2 * cv.total);
}

/* ---- Abfragen ---- */

int store_busy(void)
{
	return cv.active || up.state == UP_RX || up.state == UP_VERIFY;
}

int store_count(void)
{
	if (store_busy())
		return 0;
	int len = committed_len();
	if (len < 0)
		return 0;
	return dir_count(STORE_PTR(STORE_PAYLOAD), len);
}

int store_item(int i, const uint8_t **data, uint32_t *len, uint16_t *repeat)
{
	if (i < 0 || i >= store_count())
		return -1;
	item_t it;
	memcpy(&it, STORE_PTR(STORE_PAYLOAD) + sizeof(bundle_t)
			+ i * sizeof(item_t), sizeof(it));
	*data = STORE_PTR(STORE_PAYLOAD) + it.offset;
	*len = it.length;
	*repeat = it.repeat ? it.repeat : 1;
	return 0;
}

/* ---- Start und Task ---- */

void store_init(void)
{
	// Noch nichts im neuen Speicher, aber alte Daten da (z. B. erstes Mal
	// nach dem Flashen): gleich hier umwandeln, TMOS laeuft noch nicht
	if (store_count() || !lconv_count())
		return;
	conv_begin();
	while (conv_step())
		;
	while (verify_step())
		;
}

__attribute__((weak)) void store_event(int ev)
{
	(void)ev;
}

static uint16_t store_task(tmosTaskID id, uint16_t events)
{
	if (events & SYS_EVENT_MSG) {
		uint8_t *msg = tmos_msg_receive(id);
		if (msg)
			tmos_msg_deallocate(msg);
		return events ^ SYS_EVENT_MSG;
	}
	uint32_t t0 = TMOS_GetSystemClock();
	uint16_t done = 0;
	if (events & EVT_CONV) {
		if (conv_step())
			tmos_start_task(id, EVT_CONV, CONV_PAUSE_TICKS);
		else if (vf.who)
			tmos_set_event(id, EVT_VERIFY);
		else if (!cv.active)
			store_event(STORE_EV_CONV_DONE);
		done = EVT_CONV;
	} else if (events & EVT_VERIFY) {
		if (verify_step())
			tmos_set_event(id, EVT_VERIFY);
		done = EVT_VERIFY;
	}
	uint32_t dt = TMOS_GetSystemClock() - t0;
	if (dt > step_max)
		step_max = dt;
	return events ^ done;
}

void store_task_init(void)
{
	taskid = TMOS_ProcessEventRegister(store_task);
	if (cv.active)
		tmos_set_event(taskid, EVT_CONV);
}
