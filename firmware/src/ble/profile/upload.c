/* Neu fuer led-badge, Apache-2.0 wie die uebrige Firmware (siehe docs/firmware.md) */
/* Upload-Dienst fuer den Animationsspeicher (src/store.h), Gegenstueck:
 * tools/anim_upload.py. Ein Kennwert 0xF071 im Dienst 0xF070,
 * Writes mit oder ohne Antwort, Zahlen little endian:
 *   01 <len:u32> <crc32:u32> [flags:u8] [ziel:u8]  Beginn. Gleiches Ziel,
 *                       gleiche Laenge und CRC wie ein unterbrochener Upload:
 *                       dort fortsetzen.
 *                       flags: 1 = Verbindungsintervall 15 ms anfordern
 *                       ziel: 0 = Animationen (Standard), 1 = Startbild,
 *                       2 = Ladebild (STORE_* in src/store.h)
 *   02 <off:u32> <data>  Daten, off muss an das Bisherige anschliessen,
 *                       sonst wird das Paket verworfen (Luecke)
 *   03                  Ende: CRC pruefen, Inhaltsverzeichnis pruefen, gueltig
 *                       machen. Laeuft im Hintergrund, fertig bei state = 3
 *   04 <ziel:u8>        Start- oder Ladebild entfernen (wieder Standard)
 *   Lesen liefert store_status_t (src/store.h).
 * Bei SECURITY an muss vorher die PIN an 0xFEE1 gehen (wie beim alten Weg). */
#include "utils.h"

#include "../../store.h"
#include "../../config.h"
#include "../../legacyctrl.h"
#include "../setup.h"

enum { CMD_BEGIN = 1, CMD_DATA = 2, CMD_END = 3, CMD_CLEAR = 4 };

static const uint16_t ServiceUUID = 0xF070;
static const gattAttrType_t service = {2, (uint8_t *)&ServiceUUID};

static const uint16_t CharUUID = 0xF071;
static uint8_t CharProps = GATT_PROP_READ | GATT_PROP_WRITE
				| GATT_PROP_WRITE_NO_RSP;
static uint8_t CharVal[4];

static gattAttribute_t attr_table[] = {
	ATTR_DECLAR(primaryServiceUUID, 2, GATT_PERMIT_READ, &service),
	CHAR_DECLAR(&CharProps),
	CHAR_VAL_DECLAR(&CharUUID, 2, GATT_PERMIT_READ | GATT_PERMIT_WRITE,
			CharVal),
};

static uint8_t last = UP_OK;

static uint32_t get32(const uint8_t *p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

static bStatus_t write_handler(uint16_t conn, gattAttribute_t *attr,
				uint8_t *val, uint16_t len, uint16_t offset,
				uint8_t method)
{
	if (offset)
		return ATT_ERR_ATTR_NOT_LONG;
	if (len < 1)
		return ATT_ERR_INVALID_VALUE_SIZE;
	if (badge_cfg.ble_security && !legacy_is_authorized()) {
		last = UP_ERR_AUTH;
		return ATT_ERR_INSUFFICIENT_AUTHOR;
	}

	switch (val[0]) {
	case CMD_BEGIN:
		if (len < 9)
			return ATT_ERR_INVALID_VALUE_SIZE;
		if (len > 9 && (val[9] & 1))
			ble_request_fast_conn();
		last = store_up_begin(len > 10 ? val[10] : STORE_ANIM,
				get32(val + 1), get32(val + 5));
		break;
	case CMD_DATA:
		if (len < 5)
			return ATT_ERR_INVALID_VALUE_SIZE;
		last = store_up_data(get32(val + 1), val + 5, len - 5);
		break;
	case CMD_END:
		last = store_up_end();
		break;
	case CMD_CLEAR:
		if (len < 2)
			return ATT_ERR_INVALID_VALUE_SIZE;
		last = store_clear(val[1]);
		break;
	default:
		return ATT_ERR_INVALID_VALUE;
	}
	return SUCCESS;
}

static bStatus_t read_handler(uint16_t conn, gattAttribute_t *attr,
				uint8_t *val, uint16_t *len, uint16_t offset,
				uint16_t maxlen, uint8_t method)
{
	store_status_t s;
	store_up_status(&s);
	s.last = last;
	if (offset > sizeof(s))
		return ATT_ERR_INVALID_OFFSET;
	*len = sizeof(s) - offset < maxlen ? sizeof(s) - offset : maxlen;
	tmos_memcpy(val, (uint8_t *)&s + offset, *len);
	return SUCCESS;
}

static gattServiceCBs_t handlers = { read_handler, write_handler, NULL };

int upload_registerService(void)
{
	return GATTServApp_RegisterService(attr_table, GATT_NUM_ATTRS(attr_table),
				GATT_MAX_ENCRYPT_KEY_SIZE, &handlers);
}
