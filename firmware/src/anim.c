#include "anim.h"

#include <string.h>

#define NPIX (ANIM_W * ANIM_H)
#define HEADER_SIZE 16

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
