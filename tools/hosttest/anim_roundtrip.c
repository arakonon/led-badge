/* Host-Test fuer src/anim.c: dekodiert eine .anim-Datei (aus tools/anim_codec.py),
 * kodiert die Frames mit dem C-Encoder neu und vergleicht Byte fuer Byte.
 * Danach Zufallsframes: kodieren, dekodieren, vergleichen.
 *   clang -O2 -I firmware/src tools/hosttest/anim_roundtrip.c firmware/src/anim.c -o /tmp/x && /tmp/x anim/x.anim
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "anim.h"

static uint8_t outbuf[1 << 20];
static uint32_t outlen;

static void sink(void *ctx, uint8_t b)
{
	(void)ctx;
	outbuf[outlen++] = b;
}

static int roundtrip_file(const char *path)
{
	FILE *f = fopen(path, "rb");
	if (!f) {
		perror(path);
		return 1;
	}
	static uint8_t in[1 << 20];
	uint32_t n = fread(in, 1, sizeof(in), f);
	fclose(f);

	static anim_t a;
	if (anim_open(&a, in, n)) {
		printf("%s: kein ANIM-Kopf\n", path);
		return 1;
	}
	anim_enc_t e;
	anim_enc_init(&e, sink, NULL);
	outlen = ANIM_HEADER_SIZE;
	uint16_t fr[ANIM_W];
	uint32_t frames = a.frames;
	for (uint32_t i = 0; i < frames; i++) {
		if (anim_next(&a, fr)) {
			printf("Decoder-Fehler bei Frame %u\n", i);
			return 1;
		}
		anim_enc_frame(&e, fr);
	}
	uint32_t pred = anim_enc_size(&e);
	anim_enc_finish(&e);
	anim_header(outbuf, e.frames, a.frame_us);
	printf("%s: %u Frames, Original %u B, neu %u B, Vorhersage %u B\n", path,
		frames, n, outlen, pred + ANIM_HEADER_SIZE);
	if (outlen != n || memcmp(outbuf, in, n) || pred + ANIM_HEADER_SIZE != outlen) {
		for (uint32_t i = 0; i < n && i < outlen; i++)
			if (outbuf[i] != in[i]) {
				printf("  erste Abweichung bei Byte %u\n", i);
				break;
			}
		return 1;
	}
	printf("  byte-identisch mit dem Python-Encoder\n");
	return 0;
}

static int random_test(void)
{
	enum { N = 3000 };
	static uint16_t frames[N][ANIM_W];
	srand(1);
	memset(frames, 0, sizeof(frames));
	for (int k = 1; k < N; k++) {
		memcpy(frames[k], frames[k - 1], sizeof(frames[k]));
		int kind = rand() % 4;
		if (kind == 0)
			continue; // Wiederholung
		if (kind == 1) { // wenige Pixel
			for (int j = rand() % 20; j >= 0; j--)
				frames[k][rand() % ANIM_W] ^= 1 << (rand() % ANIM_H);
		} else if (kind == 2) { // Rauschen
			for (int x = 0; x < ANIM_W; x++)
				frames[k][x] = rand() & 0x7FF;
		} else { // Balken
			memset(frames[k], 0, sizeof(frames[k]));
			for (int x = rand() % ANIM_W; x < ANIM_W; x++)
				frames[k][x] = 0x7FF;
		}
	}
	anim_enc_t e;
	anim_enc_init(&e, sink, NULL);
	outlen = ANIM_HEADER_SIZE;
	for (int k = 0; k < N; k++)
		anim_enc_frame(&e, frames[k]);
	anim_enc_finish(&e);
	anim_header(outbuf, e.frames, 33333);

	static anim_t a;
	if (anim_open(&a, outbuf, outlen))
		return printf("Zufall: Kopf ungueltig\n"), 1;
	uint16_t fr[ANIM_W];
	for (int round = 0; round < 2; round++) // zweite Runde: Neustart am Ende
		for (int k = 0; k < N; k++) {
			if (anim_next(&a, fr) || memcmp(fr, frames[k], sizeof(fr)))
				return printf("Zufall: Abweichung bei Frame %d (Runde %d)\n", k, round), 1;
		}
	printf("Zufall: %d Frames, %u B, Rundreise OK (2 Durchlaeufe)\n", N, outlen);
	return 0;
}

int main(int argc, char **argv)
{
	int err = random_test();
	for (int i = 1; i < argc; i++)
		err |= roundtrip_file(argv[i]);
	puts(err ? "FEHLER" : "ALLES OK");
	return err;
}
