/* Neu fuer led-badge, Apache-2.0 wie die uebrige Firmware (siehe docs/firmware.md) */
/* Erzeugt von tools/make_default_sprites.py, nicht von Hand aendern */
#ifndef __DEFAULT_SPRITES_H__
#define __DEFAULT_SPRITES_H__

#include <stdint.h>

// Standard-Start- und -Ladebild (ANIM v1), solange kein eigenes gespeichert ist
extern const uint8_t default_boot_anim[625];
extern const uint8_t default_charge_anim[62];

#endif /* __DEFAULT_SPRITES_H__ */
