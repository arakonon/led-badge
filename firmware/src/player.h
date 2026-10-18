/* Neu fuer led-badge, Apache-2.0 wie die uebrige Firmware (siehe docs/firmware.md) */
#ifndef __PLAYER_H__
#define __PLAYER_H__

/* ANIMATION-Modus: spielt die Animationen aus dem Speicher (src/store.h)
 * direkt aus dem Flash ab. player_start(fb, -1): alle Eintraege
 * nacheinander, jeder so oft wie im Inhaltsverzeichnis steht.
 * player_start(fb, i): nur Eintrag i in Schleife. Wie bisher: KEY2 kurz
 * springt zum ersten (bzw. naechsten) Eintrag und bleibt dort, nach dem
 * letzten geht es wieder der Reihe nach. KEY1 kurz = Pause. */

#include <stdint.h>

void player_init(void);       // nach TMOS-Start
void player_start(volatile uint16_t *fb, int item);
void player_stop(void);
void player_next(void);
void player_pause(void);

#endif /* __PLAYER_H__ */
