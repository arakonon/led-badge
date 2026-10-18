/* Geaendert fuer led-badge, Liste der Aenderungen: docs/firmware.md */
#ifndef __BUTTON_H__
#define __BUTTON_H__

#include "CH58x_common.h"

enum keys {
	KEY1 = 0,
	KEY2,
	KEY3,
	KEY4,
	KEY_INDEX,
};

#define KEY2_PIN (GPIO_Pin_22) // PB
#define KEY1_PIN (GPIO_Pin_1) // PA

#ifdef KEY1_ACTIVE_LOW // KEY1 schaltet gegen GND (z. B. B1144C, USB-C mit RESET-Taster)
#define KEY1_IS_DOWN()		(!GPIOA_ReadPortPin(KEY1_PIN))
#define KEY1_INPUT_MODE		GPIO_ModeIN_PU
#define KEY1_WAKE_EDGE		GPIO_ITMode_FallEdge
#else
#define KEY1_IS_DOWN()		(GPIOA_ReadPortPin(KEY1_PIN))
#define KEY1_INPUT_MODE		GPIO_ModeIN_PD
#define KEY1_WAKE_EDGE		GPIO_ITMode_RiseEdge
#endif

/* Richtungstasten (hoch/heller bzw. runter/dunkler). KEY_SWAP_UPDOWN tauscht
 * sie, z. B. wenn KEY1 am Gehaeuse unten liegt. Auswaehlen (KEY1 lang),
 * Zurueck (KEY2 lang) und der Bootloader (KEY2) bleiben unveraendert */
#ifdef KEY_SWAP_UPDOWN
#define KEY_UP			KEY2
#define KEY_DOWN		KEY1
#else
#define KEY_UP			KEY1
#define KEY_DOWN		KEY2
#endif

#define isPressed(key) 		((key) ? \
				!GPIOB_ReadPortPin(KEY2_PIN) : \
				KEY1_IS_DOWN())

void btn_onOnePress(int key, void (*handler)(void));
void btn_onLongPress(int key, void (*handler)(void));
void btn_clear_pending(void);
void btn_init();
void btn_init_task(void);
void btn_tick(void);

#endif /* __BUTTON_H__ */
