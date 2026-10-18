/* Neu fuer led-badge, Apache-2.0 wie die uebrige Firmware (siehe docs/firmware.md) */
/* Machbarkeitstests: Animationen im freien Code-Flash statt im RAM.
 *
 * FTEST:   Schreibt FT_FRAMES erzeugte Frames (44 Spalten x uint16 = 88 B,
 *          also das fb-Format) ab FT_BASE in den Code-Flash, misst
 *          Loeschen/Schreiben, prueft per direktem Lesen und spielt die
 *          Frames dann direkt aus dem Flash ab.
 * BLETEST: Eigener BLE-Dienst (0xF060, Kennwert 0xF061) mit grossen Paketen.
 *          Misst den Durchsatz und schreibt die Daten auf Wunsch waehrend des
 *          Empfangs in den Flash (gegenstueck: tools/ble_bulktest.py).
 *
 * Bedienung FTEST:
 *   Ergebnisse:  KEY1 kurz = naechste Seite, KEY1 lang = Abspielen starten
 * Bedienung BLETEST:
 *   KEY1 lang = empfangene Frames abspielen (nur nach Lauf mit Flash)
 * Abspielen:     KEY1 kurz = naechstes Tempo, KEY2 kurz = von vorn,
 *                KEY1 lang = zurueck, KEY2 lang = Menue
 *
 * Protokoll BLETEST (Writes auf 0xF061, Zahlen little endian):
 *   01 <flags>          Start. flags: 1 = in den Flash schreiben,
 *                       2 = Verbindungsintervall 15 ms anfordern,
 *                       4 = 2M PHY anfordern,
 *                       8 = Datenlaengen-Erweiterung (251 B) anfordern
 *   02 <off:u32> <data> Daten, off muss genau an das Bisherige anschliessen
 *   03                  Ende: Rest schreiben, CRC32 des Flash-Inhalts bilden.
 *                       Laeuft danach im eigenen Task, fertig wenn done = 1
 *   Lesen von 0xF061 liefert bt_stats_t.
 *
 * ANIM:    Spielt eine Animation im Format "ANIM v1" (src/anim.c) ab FT_BASE
 *          ab. KEY1 kurz = Pause, KEY2 kurz = von vorn, KEY2 lang = Menue.
 *          Nach BLETEST startet KEY1 lang sie direkt, wenn eine ankam.
 */
#ifdef FLASHTEST

#include "CH58x_common.h"
#include "CH58xBLE_LIB.h"
#include "ISP583.h"

#include "flashtest.h"
#include "leddrv.h"
#include "button.h"
#include "font3x5.h"
#include "ble/setup.h"
#include "ble/profile/utils.h"
#include "anim.h"

#include <string.h>
#include <stdio.h>

#define FT_BASE        0x30000
#define FT_END         FLASH_ROM_MAX_SIZE   // 0x70000, danach folgt der DataFlash
#define FT_FRAME_SIZE  (LED_COLS * sizeof(uint16_t))
#define FT_FRAMES      2500
#define FT_CHUNK       8                    // Frames je FLASH_ROM_WRITE
#define FT_BLOCK       EEPROM_BLOCK_SIZE    // 4 KB, kleinste Loescheinheit

#define EVT_PLAY       (1 << 0)
#define EVT_STATUS     (1 << 1)
#define EVT_FINISH     (1 << 2)
#define EVT_ANIM       (1 << 3)
#define TMOS_MS(ms)    ((uint32_t)(ms) * 1000 / 625)
#define TICKS_MS(t)    ((t) * 625 / 1000)

extern void return_to_menu(void);
extern uint8_t _data_lma[], _data_vma[], _edata[];

static tmosTaskID ft_taskid = INVALID_TASK_ID;
static volatile uint16_t *ft_fb;

static struct {
	uint32_t fw_end;
	uint32_t unlock_ret, erase_ret, write_ret;
	uint32_t erase_ms, erase_max_ms;
	uint32_t write_ms, write_max_ms;
	uint32_t verify_errors, first_bad;
} res;

static int page;
static const uint8_t fps_steps[] = { 10, 25, 50, 100 };
static int fps_idx = 1;
static int frame;
static int play_frames;
static void (*play_back)(void); // KEY1 lang beim Abspielen
static int hold; // Frames, in denen die Tempo-Anzeige stehen bleibt

static void putc_small(uint16_t *buf, char c, int col, int row)
{
	if (c >= 'a' && c <= 'z')
		c -= 'a' - 'A';
	for (int i = 0; i < 4; i++) {
		if (col + i >= LED_COLS)
			break;
		buf[col + i] = (buf[col + i] & ~(0x1f << row))
				| (font3x5[c - ' '][i] << row);
	}
}

static void puts_small(uint16_t *buf, const char *s, int col, int row)
{
	for (; *s; s++, col += 4)
		putc_small(buf, *s, col, row);
}

static void show2(const char *l1, const char *l2)
{
	uint16_t buf[LED_COLS] = {0};
	puts_small(buf, l1, 0, 0);
	puts_small(buf, l2, 0, 6);
	memcpy((void *)ft_fb, buf, sizeof(buf));
}

static void progress(const char *label, int done, int total)
{
	uint16_t buf[LED_COLS] = {0};
	puts_small(buf, label, 0, 0);
	int w = (int)((uint32_t)done * LED_COLS / total);
	for (int i = 0; i < w; i++)
		buf[i] |= 0x3 << 8;
	memcpy((void *)ft_fb, buf, sizeof(buf));
}

/* Testbild: Framenummer oben links, darunter ein wandernder Balken, rechts
 * ein senkrechter Strich. Fehlende oder doppelte Frames fallen so auf. */
static void gen_frame(int k, uint16_t *buf)
{
	char num[8];
	memset(buf, 0, FT_FRAME_SIZE);
	snprintf(num, sizeof(num), "%04d", k);
	puts_small(buf, num, 0, 0);
	int x = k % LED_COLS;
	for (int i = 0; i < 6; i++)
		buf[(x + i) % LED_COLS] |= 0x3 << 8;
	buf[18 + (k % 26)] |= 0x1f;
}

static uint32_t now(void)
{
	return TMOS_GetSystemClock(); // 625 us, laeuft am RTC
}

static void run_write_test(void)
{
	static uint16_t chunk[FT_CHUNK * LED_COLS] __attribute__((aligned(4)));
	uint32_t len = (uint32_t)FT_FRAMES * FT_FRAME_SIZE;
	uint32_t erase_len = (len + FT_BLOCK - 1) / FT_BLOCK * FT_BLOCK;

	memset(&res, 0, sizeof(res));
	res.fw_end = (uint32_t)_data_lma + (uint32_t)(_edata - _data_vma);
	if (res.fw_end > FT_BASE || FT_BASE + erase_len > FT_END) {
		res.erase_ret = 0xEE; // Bereich ueberlappt die Firmware
		return;
	}

	res.unlock_ret = FLASH_EEPROM_CMD(CMD_FLASH_ROM_LOCK, 0, NULL, 0);

	uint32_t t0 = now();
	for (uint32_t a = 0; a < erase_len; a += FT_BLOCK) {
		progress("ERASE", a, erase_len);
		uint32_t t = now();
		uint32_t r = FLASH_ROM_ERASE(FT_BASE + a, FT_BLOCK);
		t = now() - t;
		if (t > res.erase_max_ms)
			res.erase_max_ms = t;
		if (r) {
			res.erase_ret = r;
			return;
		}
	}
	res.erase_ms = TICKS_MS(now() - t0);
	res.erase_max_ms = TICKS_MS(res.erase_max_ms);

	t0 = now();
	for (int k = 0; k < FT_FRAMES; k += FT_CHUNK) {
		int n = FT_FRAMES - k < FT_CHUNK ? FT_FRAMES - k : FT_CHUNK;
		if (k % 64 == 0)
			progress("WRITE", k, FT_FRAMES);
		for (int j = 0; j < n; j++)
			gen_frame(k + j, &chunk[j * LED_COLS]);
		uint32_t t = now();
		uint32_t r = FLASH_ROM_WRITE(FT_BASE + k * FT_FRAME_SIZE,
					chunk, n * FT_FRAME_SIZE);
		t = now() - t;
		if (t > res.write_max_ms)
			res.write_max_ms = t;
		if (r) {
			res.write_ret = r;
			return;
		}
	}
	res.write_ms = TICKS_MS(now() - t0);
	res.write_max_ms = TICKS_MS(res.write_max_ms);

	// Direkt aus dem Speicherabbild lesen, so wie spaeter die Anzeige
	for (int k = 0; k < FT_FRAMES; k++) {
		gen_frame(k, chunk);
		if (memcmp((const void *)(FT_BASE + k * FT_FRAME_SIZE), chunk,
				FT_FRAME_SIZE)) {
			if (!res.verify_errors)
				res.first_bad = k;
			res.verify_errors++;
		}
	}
}

static void show_page(void)
{
	char a[12], b[12];
	switch (page) {
	case 0:
		if (res.erase_ret == 0xEE) {
			show2("OVERLAP", "FW TOO BIG");
			return;
		}
		snprintf(a, sizeof(a), "ER%5luMS", res.erase_ms);
		snprintf(b, sizeof(b), "MAX%4luMS", res.erase_max_ms);
		break;
	case 1:
		snprintf(a, sizeof(a), "WR%5luMS", res.write_ms);
		snprintf(b, sizeof(b), "MAX%4luMS", res.write_max_ms);
		break;
	case 2:
		if (res.verify_errors)
			snprintf(a, sizeof(a), "BAD%6lu", res.verify_errors);
		else
			snprintf(a, sizeof(a), "VERIFY OK");
		snprintf(b, sizeof(b), "FR %d", FT_FRAMES);
		break;
	default:
		snprintf(a, sizeof(a), "U%lu E%lu W%lu", res.unlock_ret,
			res.erase_ret, res.write_ret);
		snprintf(b, sizeof(b), "%05lX", res.fw_end);
		break;
	}
	show2(a, b);
}

static void next_page(void)
{
	page = (page + 1) % 4;
	show_page();
}

static void start_play(void);

static void show_results(void)
{
	tmos_stop_task(ft_taskid, EVT_PLAY);
	page = 0;
	show_page();
	btn_onOnePress(KEY1, next_page);
	btn_onOnePress(KEY2, next_page);
	btn_onLongPress(KEY1, start_play);
	btn_onLongPress(KEY2, ft_exit);
}

static void show_fps(void)
{
	char a[12];
	snprintf(a, sizeof(a), "%d FPS", fps_steps[fps_idx]);
	show2(a, "");
	hold = fps_steps[fps_idx]; // ca. 1 s stehen lassen
}

static void restart_timer(void)
{
	tmos_stop_task(ft_taskid, EVT_PLAY);
	tmos_start_reload_task(ft_taskid, EVT_PLAY,
		TMOS_MS(1000 / fps_steps[fps_idx]));
}

static void next_fps(void)
{
	fps_idx = (fps_idx + 1) % sizeof(fps_steps);
	show_fps();
	restart_timer();
}

static void ft_rewind(void)
{
	frame = 0;
}

static void start_play(void)
{
	if (play_frames <= 0)
		return;
	tmos_stop_task(ft_taskid, EVT_STATUS);
	frame = 0;
	btn_onOnePress(KEY1, next_fps);
	btn_onOnePress(KEY2, ft_rewind);
	btn_onLongPress(KEY1, play_back);
	btn_onLongPress(KEY2, ft_exit);
	show_fps();
	restart_timer();
}

/* ---- BLE-Durchsatztest ---- */

enum { BT_START = 1, BT_DATA = 2, BT_END = 3 };
#define BT_FLAG_WRITE  0x01
#define BT_FLAG_FAST   0x02
#define BT_FLAG_2M     0x04
#define BT_FLAG_DLE    0x08
#define BT_PAGE        256

typedef struct {
	uint32_t bytes, packets, errors;
	uint32_t ms;            // erstes bis letztes Datenpaket
	uint32_t rx_crc;        // CRC32 der empfangenen Nutzdaten
	uint32_t flash_crc;     // CRC32 des Flash-Inhalts nach dem Ende
	uint32_t flash_ret;     // Fehlercode Loeschen/Schreiben, 0 = ok
	uint16_t mtu, interval; // interval in 1,25 ms
	uint8_t  done, init_status;
	uint8_t  phy;           // GAP_PHY_VAL_*: 1 = 1M, 2 = 2M
	uint8_t  dle_ret;       // Rueckgabe von LL_SetDataLength, 0xFE = nicht angefragt
} __attribute__((packed)) bt_stats_t;

static struct {
	uint8_t active, running, done, writing;
	uint32_t crc_pos;   // Fortschritt der Flash-CRC nach dem Ende
	uint8_t dle_ret;
	uint32_t bytes, packets, errors;
	uint32_t t_first, t_last;
	uint32_t rx_crc, flash_crc, flash_ret;
} bt;

static uint8_t bt_page[BT_PAGE] __attribute__((aligned(4)));
static uint32_t bt_fill;   // Bytes in bt_page
static uint32_t bt_addr;   // naechste Schreibadresse relativ zu FT_BASE
static uint32_t bt_erased; // bis hier geloescht, relativ zu FT_BASE

static uint32_t crc32_update(uint32_t crc, const uint8_t *p, uint32_t n)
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

static uint32_t bt_flush(uint32_t n)
{
	uint32_t len = (n + 3) & ~3u;
	memset(bt_page + n, 0xFF, len - n);
	while (bt_erased < bt_addr + len) {
		uint32_t r = FLASH_ROM_ERASE(FT_BASE + bt_erased, FT_BLOCK);
		if (r)
			return r;
		bt_erased += FT_BLOCK;
	}
	uint32_t r = FLASH_ROM_WRITE(FT_BASE + bt_addr, bt_page, len);
	bt_addr += len;
	return r;
}

static void bt_start(uint8_t flags)
{
	uint8_t active = bt.active;
	memset(&bt, 0, sizeof(bt));
	bt.active = active;
	bt.running = 1;
	bt.writing = flags & BT_FLAG_WRITE;
	bt_fill = bt_addr = bt_erased = 0;
	play_frames = 0;
	if (flags & BT_FLAG_FAST)
		ble_request_fast_conn();
	if (flags & BT_FLAG_2M)
		ble_request_2m_phy();
	bt.dle_ret = (flags & BT_FLAG_DLE) ? ble_request_dle() : 0xFE;
}

static void bt_data(const uint8_t *p, uint16_t len)
{
	uint32_t t = now();
	if (!bt.packets)
		bt.t_first = t;
	bt.t_last = t;
	bt.packets++;

	if (len < 5 || !bt.running) {
		bt.errors++;
		return;
	}
	uint32_t off = p[1] | p[2] << 8 | p[3] << 16 | (uint32_t)p[4] << 24;
	p += 5;
	len -= 5;
	if (off != bt.bytes || bt.bytes + len > FT_END - FT_BASE) {
		bt.errors++;
		return;
	}
	bt.rx_crc = crc32_update(bt.rx_crc, p, len);
	bt.bytes += len;

	if (!bt.writing || bt.flash_ret)
		return;
	while (len) {
		uint32_t n = BT_PAGE - bt_fill;
		if (n > len)
			n = len;
		memcpy(bt_page + bt_fill, p, n);
		bt_fill += n;
		p += n;
		len -= n;
		if (bt_fill == BT_PAGE) {
			bt.flash_ret = bt_flush(BT_PAGE);
			bt_fill = 0;
		}
	}
}

/* Nicht im GATT-Callback: Langes Blockieren dort trennte die Verbindung
 * (CRC ueber 64 KB, ca. 0,1 s). Deshalb im eigenen Task in 4-KB-Stuecken. */
static void bt_end(void)
{
	bt.running = 0;
	bt.crc_pos = 0;
	tmos_set_event(ft_taskid, EVT_FINISH);
}

static void bt_finish_step(void)
{
	if (bt.crc_pos == 0) {
		if (bt.writing && !bt.flash_ret && bt_fill)
			bt.flash_ret = bt_flush(bt_fill);
		bt_fill = 0;
	}
	if (bt.writing && !bt.flash_ret && bt.crc_pos < bt.bytes) {
		uint32_t n = bt.bytes - bt.crc_pos;
		if (n > FT_BLOCK)
			n = FT_BLOCK;
		bt.flash_crc = crc32_update(bt.flash_crc,
				(const uint8_t *)(FT_BASE + bt.crc_pos), n);
		bt.crc_pos += n;
		tmos_set_event(ft_taskid, EVT_FINISH);
		return;
	}
	bt.done = 1;
	if (bt.writing && !bt.flash_ret && !bt.errors)
		play_frames = bt.bytes / FT_FRAME_SIZE;
}

static bStatus_t bt_write(uint16_t conn, gattAttribute_t *attr, uint8_t *val,
			uint16_t len, uint16_t offset, uint8_t method)
{
	if (!bt.active)
		return ATT_ERR_WRITE_NOT_PERMITTED;
	if (offset)
		return ATT_ERR_ATTR_NOT_LONG;
	if (len < 1)
		return ATT_ERR_INVALID_VALUE_SIZE;

	switch (val[0]) {
	case BT_START:
		bt_start(len > 1 ? val[1] : 0);
		break;
	case BT_DATA:
		bt_data(val, len);
		break;
	case BT_END:
		bt_end();
		break;
	default:
		return ATT_ERR_INVALID_VALUE;
	}
	return SUCCESS;
}

static bStatus_t bt_read(uint16_t conn, gattAttribute_t *attr, uint8_t *val,
			uint16_t *len, uint16_t offset, uint16_t maxlen,
			uint8_t method)
{
	bt_stats_t s = {
		.bytes = bt.bytes,
		.packets = bt.packets,
		.errors = bt.errors,
		.ms = TICKS_MS(bt.t_last - bt.t_first),
		.rx_crc = bt.rx_crc,
		.flash_crc = bt.flash_crc,
		.flash_ret = bt.flash_ret,
		.mtu = ble_conn_mtu(),
		.interval = ble_conn_interval(),
		.done = bt.done,
		.init_status = ble_init_status,
		.phy = ble_conn_phy(),
		.dle_ret = bt.dle_ret,
	};
	if (offset > sizeof(s))
		return ATT_ERR_INVALID_OFFSET;
	*len = sizeof(s) - offset < maxlen ? sizeof(s) - offset : maxlen;
	memcpy(val, (uint8_t *)&s + offset, *len);
	return SUCCESS;
}

static const uint16_t bt_service_uuid = 0xF060;
static const gattAttrType_t bt_service = {2, (uint8_t *)&bt_service_uuid};
static const uint16_t bt_char_uuid = 0xF061;
static uint8_t bt_char_props = GATT_PROP_READ | GATT_PROP_WRITE
				| GATT_PROP_WRITE_NO_RSP;
static uint8_t bt_char_val[4];

static gattAttribute_t bt_attrs[] = {
	ATTR_DECLAR(primaryServiceUUID, 2, GATT_PERMIT_READ, &bt_service),
	CHAR_DECLAR(&bt_char_props),
	CHAR_VAL_DECLAR(&bt_char_uuid, 2, GATT_PERMIT_READ | GATT_PERMIT_WRITE,
			bt_char_val),
};

static gattServiceCBs_t bt_handlers = { bt_read, bt_write, NULL };

int bletest_registerService(void)
{
	return GATTServApp_RegisterService(bt_attrs, GATT_NUM_ATTRS(bt_attrs),
				GATT_MAX_ENCRYPT_KEY_SIZE, &bt_handlers);
}

static void bt_status(void)
{
	char a[12], b[12];
	uint32_t ms = TICKS_MS(bt.t_last - bt.t_first);
	uint32_t kbs10 = ms ? bt.bytes * 10 / ms : 0; // Bytes/ms = KB/s

	if (ble_init_status) {
		snprintf(a, sizeof(a), "BLE INIT");
		snprintf(b, sizeof(b), "ERR %u", ble_init_status);
	} else if (!bt.running && !bt.done) {
		uint16_t ci = ble_conn_interval();
		snprintf(a, sizeof(a), ci ? "CONNECTED" : "BLE READY");
		if (ci)
			snprintf(b, sizeof(b), "%uMS M%u", ci * 5 / 4,
				ble_conn_mtu());
		else
			b[0] = 0;
	} else {
		if (bt.errors || bt.flash_ret)
			snprintf(a, sizeof(a), "E%lu F%lu", bt.errors,
				bt.flash_ret);
		else
			snprintf(a, sizeof(a), "%s%5luK", bt.done ? "OK" : "RX",
				bt.bytes / 1024);
		snprintf(b, sizeof(b), "%lu.%luKB/S", kbs10 / 10, kbs10 % 10);
	}
	show2(a, b);
}

static void play_received(void);

static void bt_show(void)
{
	tmos_stop_task(ft_taskid, EVT_PLAY);
	tmos_stop_task(ft_taskid, EVT_ANIM);
	btn_onOnePress(KEY1, NULL);
	btn_onOnePress(KEY2, NULL);
	btn_onLongPress(KEY1, play_received);
	btn_onLongPress(KEY2, ft_exit);
	play_back = bt_show;
	bt_status();
	tmos_start_reload_task(ft_taskid, EVT_STATUS, TMOS_MS(250));
}

void bletest_start(uint16_t *fb)
{
	ft_fb = fb;
	memset(&bt, 0, sizeof(bt));
	bt.active = 1;
	play_frames = 0;
	ble_enable_advertise();
	bt_show();
}

/* ---- Animation "ANIM v1" ---- */

static anim_t anim;
static uint8_t anim_paused;
static uint32_t anim_t0, anim_shown; // Zeitbasis in TMOS-Ticks, Frames seit t0

static void anim_restart_clock(void)
{
	anim_t0 = now();
	anim_shown = 0;
}

static void anim_schedule(void)
{
	// Absolut ab t0 rechnen, sonst summieren sich Rundung und Laufzeit
	uint32_t target = anim_t0 + anim_shown * anim.frame_us / 625;
	int32_t delta = (int32_t)(target - now());
	tmos_start_task(ft_taskid, EVT_ANIM, delta < 1 ? 1 : delta);
}

static void anim_step(void)
{
	if (anim_paused)
		return;
	if (anim.frame >= anim.frames)
		anim_restart_clock(); // neuer Durchlauf
	if (anim_next(&anim, (uint16_t *)ft_fb)) {
		show2("ANIM", "DATA ERR");
		return;
	}
	anim_shown++;
	anim_schedule();
}

static void anim_pause(void)
{
	anim_paused = !anim_paused;
	if (!anim_paused) {
		anim_restart_clock();
		anim_step();
	}
}

static void anim_from_start(void)
{
	anim_rewind(&anim);
	anim_paused = 0;
	tmos_stop_task(ft_taskid, EVT_ANIM);
	anim_restart_clock();
	anim_step();
}

static int anim_play(void (*back)(void))
{
	if (anim_open(&anim, (const uint8_t *)FT_BASE, FT_END - FT_BASE))
		return -1;
	tmos_stop_task(ft_taskid, EVT_STATUS);
	tmos_stop_task(ft_taskid, EVT_PLAY);
	btn_onOnePress(KEY1, anim_pause);
	btn_onOnePress(KEY2, anim_from_start);
	btn_onLongPress(KEY1, back);
	btn_onLongPress(KEY2, ft_exit);
	anim_from_start();
	return 0;
}

// Nach BLETEST: ANIM-Datei abspielen, sonst rohe 88-B-Frames
static void play_received(void)
{
	tmos_stop_task(ft_taskid, EVT_ANIM);
	if (bt.done && anim_play(bt_show) == 0)
		return;
	start_play();
}

void anim_start(uint16_t *fb)
{
	ft_fb = fb;
	if (anim_play(NULL)) {
		show2("NO ANIM", "");
		btn_onOnePress(KEY1, NULL);
		btn_onOnePress(KEY2, NULL);
		btn_onLongPress(KEY1, NULL);
		btn_onLongPress(KEY2, ft_exit);
	}
}

/* ---- gemeinsam ---- */

static uint16_t ft_task(tmosTaskID id, uint16_t events)
{
	if (events & SYS_EVENT_MSG) {
		uint8_t *msg = tmos_msg_receive(id);
		if (msg)
			tmos_msg_deallocate(msg);
		return events ^ SYS_EVENT_MSG;
	}
	if (events & EVT_PLAY) {
		if (hold > 0) {
			hold--;
		} else if (play_frames > 0) {
			memcpy((void *)ft_fb,
				(const void *)(FT_BASE + frame * FT_FRAME_SIZE),
				FT_FRAME_SIZE);
			if (++frame >= play_frames)
				frame = 0;
		}
		return events ^ EVT_PLAY;
	}
	if (events & EVT_STATUS) {
		bt_status();
		return events ^ EVT_STATUS;
	}
	if (events & EVT_FINISH) {
		bt_finish_step();
		return events ^ EVT_FINISH;
	}
	if (events & EVT_ANIM) {
		anim_step();
		return events ^ EVT_ANIM;
	}
	return 0;
}

void ft_exit(void)
{
	tmos_stop_task(ft_taskid, EVT_ANIM);
	tmos_stop_task(ft_taskid, EVT_PLAY);
	tmos_stop_task(ft_taskid, EVT_STATUS);
	if (bt.active) {
		bt.active = 0;
		ble_disable_advertise();
	}
	return_to_menu();
}

void flashtest_init(void)
{
	ft_taskid = TMOS_ProcessEventRegister(ft_task);
}

void flashtest_start(uint16_t *fb)
{
	ft_fb = fb;
	btn_onOnePress(KEY1, NULL);
	btn_onOnePress(KEY2, NULL);
	btn_onLongPress(KEY1, NULL);
	btn_onLongPress(KEY2, NULL);
	run_write_test();
	btn_clear_pending(); // Tastendruecke waehrend des Schreibens verwerfen
	play_frames = (res.verify_errors || res.erase_ret || res.write_ret)
			? 0 : FT_FRAMES;
	play_back = show_results;
	show_results();
}

#endif /* FLASHTEST */
