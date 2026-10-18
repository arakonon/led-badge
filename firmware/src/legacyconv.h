/* Neu fuer led-badge, Apache-2.0 wie die uebrige Firmware (siehe docs/firmware.md) */
#ifndef __LEGACYCONV_H__
#define __LEGACYCONV_H__

/* Rechnet eine Nachricht im alten Format (Header "wang" im DataFlash, wie von
 * der Hersteller-App, Badge Studio und badge.py gesendet) in Einzelbilder um.
 * Benutzt dieselben Effekte wie bisher die Anzeige (src/animation.c), dazu
 * Blinken (500 ms) und Lauflicht-Rahmen (100 ms). Ein Durchlauf entspricht
 * einem Durchlauf der Nachricht in der alten Anzeige.
 * RAM: nur die Nachricht selbst (2 B je Spalte). */

#include <stdint.h>

#include "bmlist.h"
#include "leddrv.h"

typedef struct {
	bm_t *bm;
	int (*ani)(bm_t *bm, uint16_t *fb);
	uint8_t is_flash, is_marquee;
	uint32_t tick_ms;   // Takt der Effekte, 200 ms - 25 ms * Tempo
	uint32_t base_ms;   // Abstand der Einzelbilder
	uint32_t t_ms;      // Zeit des naechsten Einzelbilds
	uint8_t last;       // letzter Takt des Durchlaufs ist gerendert
	uint16_t content[LED_COLS];
} lconv_t;

int lconv_count(void);              // Anzahl gespeicherter Nachrichten (0..8)
// 0 = ok, -1 = keine Nachricht n, -2 = kein RAM
int lconv_open(lconv_t *c, int n);
void lconv_rewind(lconv_t *c);
// Schreibt das naechste Einzelbild. 1 = es folgen weitere, 0 = Ende des Durchlaufs
int lconv_next(lconv_t *c, uint16_t *out);
void lconv_close(lconv_t *c);

#endif /* __LEGACYCONV_H__ */
