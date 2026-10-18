/* Geaendert fuer led-badge, Liste der Aenderungen: docs/firmware.md */
#ifndef __LEDDRV_H__
#define __LEDDRV_H__

#include "CH58x_common.h"

#define LED_COLS 44
#define LED_ROWS 11

#define BRIGHTNESS_LEVELS   (4)

#ifdef DRVTEST
// 0 = normal (Quelle 20 mA, Senken 5 mA), 1 = alte Regel (> 5 LEDs: alle
// 20 mA), 2 = immer 5 mA, 3 = immer 20 mA, 4 = normal mit 45 Hz
#define DRVTEST_MODES 5
extern volatile int led_drvtest_mode;
#endif

typedef struct {
	uint32_t out_A, dir_A, drv_A;
	uint32_t out_B, dir_B, drv_B;
} led_dcol_t;

void led_prepare2dcol(led_dcol_t *d, int dcol, uint16_t col1_val, uint16_t col2_val);
void led_show(const led_dcol_t *d);
void leds_off(void);

void led_init();
void leds_releaseall();
void led_write2dcol(int dcol, uint16_t col1_val, uint16_t col2_val);
void led_write2row_raw(int row, int which_half, uint32_t val);

#endif /* __LEDDRV_H__ */
