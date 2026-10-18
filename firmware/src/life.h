/* Neu fuer led-badge, Apache-2.0 wie die uebrige Firmware (siehe docs/firmware.md) */
#ifndef LIFE_H
#define LIFE_H

#include <stdint.h>

void life_init(void);
void life_start(uint16_t *fb);

#endif // LIFE_H
