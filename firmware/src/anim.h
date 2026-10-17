#ifndef __ANIM_H__
#define __ANIM_H__

/* Decoder fuer das Animationsformat "ANIM v1" (Encoder und Beschreibung:
 * ~/led-badge/tools/anim_codec.py). Liest den Bitstrom direkt aus dem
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

#endif /* __ANIM_H__ */
