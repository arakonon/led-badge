/* Geaendert fuer led-badge, Liste der Aenderungen: docs/firmware.md */
#ifndef __BLE_SETUP_H__
#define __BLE_SETUP_H__

#include <stdint.h>

void tmos_clockInit(void);
void ble_hardwareInit(void);
void peripheral_init(void);

void ble_enable_advertise();
void ble_disable_advertise();  // trennt auch eine bestehende Verbindung

extern uint8_t ble_init_status;
uint16_t ble_conn_interval(void);   // Einheiten von 1,25 ms, 0 = nicht verbunden
uint16_t ble_conn_mtu(void);
void ble_request_fast_conn(void);
void ble_request_2m_phy(void);
uint8_t ble_request_dle(void);       // 0 = Anfrage gestartet
uint8_t ble_conn_phy(void);         // GAP_PHY_VAL_*, 0 = unbekannt

#endif /* __BLE_SETUP_H__ */
