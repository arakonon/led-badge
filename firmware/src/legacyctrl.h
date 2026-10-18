/* Geaendert fuer led-badge, Liste der Aenderungen: docs/firmware.md */
#ifndef __LEGACYCTRL_H__
#define __LEGACYCTRL_H__

#include <stdint.h>

void handle_after_rx();
int legacy_ble_rx(uint8_t *val, uint16_t len);
int legacy_usb_rx(uint8_t *buf, uint16_t len);

void legacy_set_auth_code(uint16_t code);  // called from main.c on BT-PAIRING entry
void legacy_reset_auth();                   // called from peripheral.c on disconnect
void legacy_bypass_auth();
int legacy_is_authorized(void);

void clock_set_time(int hour, int minute, int second); // main.c, CLOCK MODE
// main.c: Fortschritt anzeigen, Empfang fertig (Umwandlung laeuft dann noch)
void legacy_rx_progress(uint32_t done, uint32_t total);
void legacy_rx_finished(void);

#endif /* __LEGACYCTRL_H__ */