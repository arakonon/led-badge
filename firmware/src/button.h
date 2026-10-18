/* Geaendert fuer led-badge, Liste der Aenderungen: docs/firmware.md */
#ifndef __BUTTON_H__
#define __BUTTON_H__

#include "CH58x_common.h"
#include "config.h"

enum keys {
	KEY1 = 0,
	KEY2,
	KEY3,
	KEY4,
	KEY_INDEX,
};

#define KEY2_PIN (GPIO_Pin_22) // PB
#define KEY1_PIN (GPIO_Pin_1) // PA

/* KEY1 schaltet je nach Platine gegen GND (B1144C_260404) oder gegen VCC
 * (B1144C_250901, wie upstream erwartet), key1_down() erkennt beides */
int key1_down(void);
int key1_active_high(void);
void key1_set_active_high(int high);
void key1_wake_cfg(void);

/* Richtungstasten (hoch/heller bzw. runter/dunkler), per SETTINGS -> KEYS
 * waehlbar (badge_cfg.key_swap). Auswaehlen (KEY1 lang), Zurueck (KEY2 lang)
 * und der Bootloader (KEY2) bleiben unveraendert */
#define KEY_UP			(badge_cfg.key_swap ? KEY2 : KEY1)
#define KEY_DOWN		(badge_cfg.key_swap ? KEY1 : KEY2)

#define isPressed(key) 		((key) ? \
				!GPIOB_ReadPortPin(KEY2_PIN) : \
				key1_down())

void btn_onOnePress(int key, void (*handler)(void));
void btn_onLongPress(int key, void (*handler)(void));
void btn_clear_pending(void);
void btn_init();
void btn_init_task(void);
void btn_tick(void);

#endif /* __BUTTON_H__ */
