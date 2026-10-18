/* Neu fuer led-badge, Apache-2.0 wie die uebrige Firmware (siehe docs/firmware.md) */
#include "anim.h"

#include <string.h>

#define NPIX (ANIM_W * ANIM_H)
#define HEADER_SIZE ANIM_HEADER_SIZE

enum { OP_XOR = 0, OP_RLE = 1, OP_REPEAT = 2 };
#define K_XOR   3
#define K_RLE   2
#define K_REP   2
#define K_COUNT 4

static int getbit(anim_t *a)
{
	if (a->bit >= a->nbits) {
		a->err = 1;
		return 1; // beendet auch Gamma-Schleifen
	}
	int v = (a->data[a->bit >> 3] >> (7 - (a->bit & 7))) & 1;
	a->bit++;
	return v;
}

static uint32_t getbits(anim_t *a, int n)
{
	uint32_t v = 0;
	while (n-- > 0)
		v = (v << 1) | getbit(a);
	return v;
}

static uint32_t eg_gamma(anim_t *a)
{
	int z = 0;
	while (!getbit(a)) {
		if (++z > 24) {
			a->err = 1;
			return 1;
		}
	}
	return (1u << z) | getbits(a, z);
}

static uint32_t eg(anim_t *a, int k)
{
	uint32_t hi = eg_gamma(a) - 1;
	return (hi << k) | getbits(a, k);
}

// Pixel i in Schlangenlinie: gerade Spalten von oben, ungerade von unten
static void toggle(uint16_t *f, uint32_t i)
{
	uint32_t x = i / ANIM_H, yy = i % ANIM_H;
	uint32_t y = (x & 1) ? ANIM_H - 1 - yy : yy;
	f[x] ^= 1 << y;
}

int anim_open(anim_t *a, const uint8_t *base, uint32_t maxlen)
{
	struct {
		char magic[4];
		uint16_t version, hsize;
		uint32_t frames, frame_us;
	} h;

	memset(a, 0, sizeof(*a));
	if (maxlen < HEADER_SIZE)
		return -1;
	memcpy(&h, base, sizeof(h));
	if (memcmp(h.magic, "ANIM", 4) || h.version != 1
			|| h.hsize < HEADER_SIZE || h.hsize >= maxlen
			|| h.frames == 0 || h.frame_us == 0)
		return -1;

	a->data = base + h.hsize;
	a->nbits = (maxlen - h.hsize) * 8;
	a->frames = h.frames;
	a->frame_us = h.frame_us;
	return 0;
}

void anim_rewind(anim_t *a)
{
	a->frame = 0;
	a->bit = 0;
	a->repeat = 0;
	a->err = 0;
	memset(a->cur, 0, sizeof(a->cur));
}

int anim_next(anim_t *a, uint16_t *out)
{
	if (a->frame >= a->frames || a->err)
		anim_rewind(a);

	if (a->repeat) {
		a->repeat--;
	} else {
		uint32_t pos, n;
		switch (getbits(a, 2)) {
		case OP_XOR:
			n = eg(a, K_COUNT);
			pos = (uint32_t)-1;
			while (n-- && !a->err) {
				pos += eg(a, K_XOR) + 1;
				if (pos >= NPIX) {
					a->err = 1;
					break;
				}
				toggle(a->cur, pos);
			}
			break;
		case OP_RLE: {
			int val = 0;
			memset(a->cur, 0, sizeof(a->cur));
			pos = 0;
			while (pos < NPIX && !a->err) {
				n = eg(a, K_RLE);
				if (n > NPIX - pos) {
					a->err = 1;
					break;
				}
				if (val)
					for (uint32_t i = pos; i < pos + n; i++)
						toggle(a->cur, i);
				pos += n;
				val ^= 1;
			}
			break;
		}
		case OP_REPEAT:
			a->repeat = eg(a, K_REP);
			break;
		default:
			a->err = 1;
		}
	}

	a->frame++;
	memcpy(out, a->cur, sizeof(a->cur));
	return a->err ? -1 : 0;
}

/* ---- Encoder ---- */

static int bitlen(uint32_t v)
{
	return v ? 32 - __builtin_clz(v) : 0;
}

static uint32_t eg_len(uint32_t v, int k)
{
	return 2 * bitlen((v >> k) + 1) - 1 + k;
}

static void putbits(anim_enc_t *e, uint32_t v, int n)
{
	e->nbits += n;
	while (n-- > 0) {
		e->acc = (e->acc << 1) | ((v >> n) & 1);
		if (++e->nacc == 8) {
			if (e->out)
				e->out(e->ctx, e->acc);
			e->acc = e->nacc = 0;
		}
	}
}

static void put_eg(anim_enc_t *e, uint32_t v, int k)
{
	uint32_t g = (v >> k) + 1;
	int n = bitlen(g);
	putbits(e, 0, n - 1);
	putbits(e, g, n);
	putbits(e, v & ((1u << k) - 1), k);
}

// Frame in Schlangenlinie umsortieren, damit der Encoder ohne Division auskommt
static void snake(const uint16_t *f, uint32_t *b)
{
	memset(b, 0, ANIM_SCAN_WORDS * sizeof(uint32_t));
	uint32_t i = 0;
	for (int x = 0; x < ANIM_W; x++) {
		uint32_t c = f[x];
		for (int yy = 0; yy < ANIM_H; yy++, i++) {
			int y = (x & 1) ? ANIM_H - 1 - yy : yy;
			if ((c >> y) & 1)
				b[i >> 5] |= 1u << (i & 31);
		}
	}
}

static inline int sbit(const uint32_t *b, uint32_t i)
{
	return (b[i >> 5] >> (i & 31)) & 1;
}

static void flush_repeat(anim_enc_t *e)
{
	if (!e->repeat)
		return;
	putbits(e, OP_REPEAT, 2);
	put_eg(e, e->repeat - 1, K_REP);
	e->repeat = 0;
}

void anim_enc_init(anim_enc_t *e, void (*out)(void *ctx, uint8_t byte),
			void *ctx)
{
	memset(e, 0, sizeof(*e));
	e->out = out;
	e->ctx = ctx;
}

void anim_enc_frame(anim_enc_t *e, const uint16_t *frame)
{
	uint32_t f[ANIM_SCAN_WORDS];
	snake(frame, f);
	e->frames++;

	if (!memcmp(f, e->prev, sizeof(f))) {
		e->repeat++;
		return;
	}
	flush_repeat(e);

	// Laenge beider Varianten bestimmen
	uint32_t xor_bits = 2, rle_bits = 2, n = 0, last = (uint32_t)-1, run = 0;
	for (int w = 0; w < ANIM_SCAN_WORDS; w++) {
		uint32_t d = f[w] ^ e->prev[w];
		while (d) {
			uint32_t i = w * 32 + __builtin_ctz(d);
			xor_bits += eg_len(i - last - 1, K_XOR);
			last = i;
			n++;
			d &= d - 1;
		}
	}
	xor_bits += eg_len(n, K_COUNT);
	int val = 0;
	for (uint32_t i = 0; i < NPIX; i++) {
		if (sbit(f, i) != val) {
			rle_bits += eg_len(run, K_RLE);
			run = 0;
			val ^= 1;
		}
		run++;
	}
	rle_bits += eg_len(run, K_RLE);

	if (xor_bits <= rle_bits) {
		putbits(e, OP_XOR, 2);
		put_eg(e, n, K_COUNT);
		last = (uint32_t)-1;
		for (int w = 0; w < ANIM_SCAN_WORDS; w++) {
			uint32_t d = f[w] ^ e->prev[w];
			while (d) {
				uint32_t i = w * 32 + __builtin_ctz(d);
				put_eg(e, i - last - 1, K_XOR);
				last = i;
				d &= d - 1;
			}
		}
	} else {
		putbits(e, OP_RLE, 2);
		val = 0;
		run = 0;
		for (uint32_t i = 0; i < NPIX; i++) {
			if (sbit(f, i) != val) {
				put_eg(e, run, K_RLE);
				run = 0;
				val ^= 1;
			}
			run++;
		}
		put_eg(e, run, K_RLE);
	}
	memcpy(e->prev, f, sizeof(f));
}

void anim_enc_finish(anim_enc_t *e)
{
	flush_repeat(e);
	if (e->nacc) {
		int pad = 8 - e->nacc;
		putbits(e, 0, pad);
		e->nbits -= pad;
	}
}

uint32_t anim_enc_size(const anim_enc_t *e)
{
	uint32_t bits = e->nbits;
	if (e->repeat)
		bits += 2 + eg_len(e->repeat - 1, K_REP);
	return (bits + 7) / 8;
}

void anim_header(uint8_t *h, uint32_t frames, uint32_t frame_us)
{
	memcpy(h, "ANIM", 4);
	h[4] = 1;   // Version
	h[5] = 0;
	h[6] = ANIM_HEADER_SIZE;
	h[7] = 0;
	for (int i = 0; i < 4; i++) {
		h[8 + i] = frames >> (8 * i);
		h[12 + i] = frame_us >> (8 * i);
	}
}
