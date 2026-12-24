/* Geaendert fuer led-badge, Liste der Aenderungen: docs/firmware.md */
#ifndef __RESET_H__
#define __RESET_H__

#define CHARGE_STT_PIN      GPIO_Pin_0 // PA0

/* Reset in den ROM-Bootloader, der dabei KEY2 (PB22) prueft (s. power.c) */
void reset_jump(void);

void power_init();
void poweroff();
int batt_raw();
int charging_status();
int batt_raw2percent(int r);
int batt_raw2mv(int r);
int chip_temperature();

#endif /* __RESET_H__ */
