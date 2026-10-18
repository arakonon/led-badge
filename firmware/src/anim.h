/* Neu fuer led-badge, Apache-2.0 wie die uebrige Firmware (siehe docs/firmware.md) */
#ifndef __ANIM_H__
#define __ANIM_H__

/* Decoder fuer das Animationsformat "ANIM v1" (Encoder und Beschreibung:
 * tools/anim_codec.py). Liest den Bitstrom direkt aus dem
 * Speicherabbild des Flash, RAM-Bedarf nur dieses struct. */

#include <stdint.h>

#define ANIM_W 44
#define ANIM_H 11

typedef struct {
	const uint8_t *data;   // Bitstrom (nach dem Kopf)
	uint32_t nbits;        // hoechstens so viele Bits lesen
	uint32_t frames;       // Anzahl Frames laut Kopf
	uint32_t frame_us;     // Dauer eines Frames
	uint32_t frame;        // Nummer des naechsten Frames
	uint32_t bit;          // Leseposition im Bitstrom
	uint32_t repeat;       // so oft noch das aktuelle Frame wiederholen
	uint16_t cur[ANIM_W];  // aktuelles Frame im fb-Format
	uint8_t err;
} anim_t;

// 0 = ok, -1 = kein gueltiger Kopf
int anim_open(anim_t *a, const uint8_t *base, uint32_t maxlen);
void anim_rewind(anim_t *a);
// Schreibt das naechste Frame nach out (fb-Format), faengt am Ende von vorn
// an. 0 = ok, -1 = Bitstrom kaputt
int anim_next(anim_t *a, uint16_t *out);

/* Encoder, gleiches Verfahren wie tools/anim_codec.py (je Frame das kuerzere
 * aus XOR und Lauflaengen, gleiche Frames als Wiederholung). Gibt nur den
 * Bitstrom aus, den Kopf schreibt der Aufrufer (anim_header()). */
#define ANIM_SCAN_WORDS ((ANIM_W * ANIM_H + 31) / 32)

typedef struct {
	uint32_t prev[ANIM_SCAN_WORDS]; // letztes Frame in Schlangenlinie, Bit i = Pixel i
	uint32_t repeat;        // so viele gleiche Frames warten noch
	uint32_t nbits;         // bisher ausgegebene Bits
	uint32_t frames;
	uint8_t acc, nacc;      // angefangenes Byte
	void (*out)(void *ctx, uint8_t byte); // NULL = nur zaehlen
	void *ctx;
} anim_enc_t;

#define ANIM_HEADER_SIZE 16

void anim_enc_init(anim_enc_t *e, void (*out)(void *ctx, uint8_t byte),
			void *ctx);
void anim_enc_frame(anim_enc_t *e, const uint16_t *frame);
// Gibt die wartende Wiederholung und das letzte Byte aus
void anim_enc_finish(anim_enc_t *e);
// Bytes des Bitstroms, wenn jetzt anim_enc_finish() kaeme
uint32_t anim_enc_size(const anim_enc_t *e);
void anim_header(uint8_t *h, uint32_t frames, uint32_t frame_us);

#endif /* __ANIM_H__ */
