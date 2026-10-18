/* Neu fuer led-badge, Apache-2.0 wie die uebrige Firmware (siehe docs/firmware.md) */
#include <stdint.h>
#include <string.h>

#include "ISP583.h"

#include "legacyconv.h"
#include "data.h"

int ani_scroll_left(bm_t *bm, uint16_t *fb);
int ani_scroll_right(bm_t *bm, uint16_t *fb);
int ani_scroll_up(bm_t *bm, uint16_t *fb);
int ani_scroll_down(bm_t *bm, uint16_t *fb);
int ani_fixed(bm_t *bm, uint16_t *fb);
int ani_animation(bm_t *bm, uint16_t *fb);
int ani_snowflake(bm_t *bm, uint16_t *fb);
int ani_picture(bm_t *bm, uint16_t *fb);
int ani_laser(bm_t *bm, uint16_t *fb);
void ani_marque(bm_t *bm, uint16_t *fb, int step);

#define FLASH_MS   500
#define MARQUE_MS  100

static int (*const animations[])(bm_t *bm, uint16_t *fb) = {
	ani_scroll_left,
	ani_scroll_right,
	ani_scroll_up,
	ani_scroll_down,
	ani_fixed,
	ani_animation,
	ani_snowflake,
	ani_picture,
	ani_laser,
};

static uint32_t gcd(uint32_t a, uint32_t b)
{
	while (b) {
		uint32_t t = a % b;
		a = b;
		b = t;
	}
	return a;
}

static int read_header(data_legacy_t *h)
{
	data_get_header(h);
	return memcmp(h->header, "wang", 5) ? -1 : 0;
}

int lconv_count(void)
{
	data_legacy_t h;
	if (read_header(&h))
		return 0;
	int n = 0;
	for (int i = 0; i < 8; i++)
		if (h.sizes[i])
			n++;
	return n;
}

int lconv_open(lconv_t *c, int n)
{
	data_legacy_t h;
	memset(c, 0, sizeof(*c));
	if (n < 0 || n >= 8 || read_header(&h))
		return -1;
	uint32_t cols = bswap16(h.sizes[n]); // Byte-Spalten zu 8 px
	if (cols == 0)
		return -1;
	uint32_t offs = LEGACY_HEADER_SIZE
			+ bigendian16_sum(h.sizes, n) * LED_ROWS;

	c->bm = bm_new(cols * 8);
	if (!c->bm)
		return -2;
	/* Ein einziger EEPROM_READ: jeder Aufruf setzt vorher den Flash-
	 * Controller zurueck und kostet Millisekunden (je Spalte gelesen stand
	 * TMOS bei 18 Spalten 147 ms, die BLE-Verbindung riss ab). Die Rohdaten
	 * (11 B je Byte-Spalte) kommen ans Ende des Pixelpuffers (16 B je
	 * Byte-Spalte) und werden von vorn umgerechnet. Spalte i schreibt
	 * [16i, 16i+16), die Rohdaten von Spalte i+1 beginnen bei 5n+11(i+1),
	 * das ueberschneidet sich nie. */
	uint8_t *raw = (uint8_t *)c->bm->buf + cols * (16 - LED_ROWS);
	EEPROM_READ(offs, raw, cols * LED_ROWS);
	for (uint32_t i = 0; i < cols; i++) {
		uint8_t chunk[LED_ROWS];
		memcpy(chunk, raw + i * LED_ROWS, LED_ROWS);
		chunk2buffer(chunk, LED_ROWS, &c->bm->buf[8 * i]);
	}

	c->bm->modes = h.modes[n];
	c->is_flash = (h.flash >> n) & 1;
	c->is_marquee = (h.marquee >> n) & 1;

	uint32_t a = LEGACY_GET_ANIMATION(h.modes[n]);
	c->ani = animations[a < sizeof(animations) / sizeof(animations[0]) ? a : 0];
	uint32_t s = LEGACY_GET_SPEED(h.modes[n]);
	c->tick_ms = 200 - 25 * (s > 7 ? 7 : s);
	c->base_ms = c->tick_ms;
	if (c->is_marquee)
		c->base_ms = gcd(c->base_ms, MARQUE_MS);
	if (c->is_flash)
		c->base_ms = gcd(c->base_ms, FLASH_MS);
	return 0;
}

void lconv_rewind(lconv_t *c)
{
	c->bm->anim_step = 0;
	c->t_ms = 0;
	c->last = 0;
}

int lconv_next(lconv_t *c, uint16_t *out)
{
	if (c->t_ms % c->tick_ms == 0)
		c->last = c->ani(c->bm, c->content) == 0;

	memcpy(out, c->content, sizeof(c->content));
	if (c->is_flash && (c->t_ms / FLASH_MS) & 1)
		memset(out, 0, sizeof(c->content));
	if (c->is_marquee)
		ani_marque(c->bm, out, c->t_ms / MARQUE_MS);

	c->t_ms += c->base_ms;
	// Durchlauf endet mit dem letzten Einzelbild des letzten Takts
	return !(c->last && c->t_ms % c->tick_ms == 0);
}

void lconv_close(lconv_t *c)
{
	if (c->bm)
		bm_free(c->bm);
	c->bm = NULL;
}
