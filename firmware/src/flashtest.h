/* Neu fuer led-badge, Apache-2.0 wie die uebrige Firmware (siehe docs/firmware.md) */
#ifndef __FLASHTEST_H__
#define __FLASHTEST_H__

#include <stdint.h>

void flashtest_init(void);
void flashtest_start(uint16_t *fb);
void ft_exit(void);

void bletest_start(uint16_t *fb);
int bletest_registerService(void);
void anim_start(uint16_t *fb);

#endif /* __FLASHTEST_H__ */
