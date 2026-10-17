#include "data.h"
#include "power.h"
#include "leddrv.h"
#include "config.h"
#include "debug.h"
#include "legacyctrl.h"
#include "CH58x_common.h"
#include "usb/usb.h"
#include "store.h"
#include "CH58xBLE_LIB.h"

static uint16_t auth_code = 0;
static uint8_t  authorized = 0;

void legacy_set_auth_code(uint16_t code)
{
	auth_code  = code;
	authorized = 0;
}

void legacy_reset_auth()
{
	authorized = 0;
}

int legacy_ble_rx(uint8_t *val, uint16_t len)
{
	_TRACE();
	static uint16_t c, data_len, n;
	static uint8_t *data;

	if (len != LEGACY_TRANSFER_WIDTH) {
		char buf[32];
		int blen = snprintf(buf, sizeof(buf), "BLE: width mismatch %d\n", len);
		cdc_tx_poll((uint8_t *)buf, blen, 10);
		return -1;
	}

	if (badge_cfg.ble_security && !authorized) {
		if (!memcmp(val, "wang", 4)) {
			char buf[32];
			int blen = snprintf(buf, sizeof(buf), "BLE: rejected - not authed\n");
			cdc_tx_poll((uint8_t *)buf, blen, 10);
			return -4;
		}

		if (len >= 4
			&& val[0] >= '0' && val[0] <= '9'
			&& val[1] >= '0' && val[1] <= '9'
			&& val[2] >= '0' && val[2] <= '9'
			&& val[3] >= '0' && val[3] <= '9')
		{
			uint16_t attempt = (val[0] - '0') * 1000
			                 + (val[1] - '0') * 100
			                 + (val[2] - '0') * 10
			                 + (val[3] - '0');

			if (attempt == auth_code) {
				authorized = 1;
				char buf[32];
				int blen = snprintf(buf, sizeof(buf), "BLE: auth OK\n");
				cdc_tx_poll((uint8_t *)buf, blen, 10);
				return 0;
			} else {
				char buf[48];
				int blen = snprintf(buf, sizeof(buf), "BLE: wrong code got=%04d exp=%04d\n", attempt, auth_code);
				cdc_tx_poll((uint8_t *)buf, blen, 10);
				return -5;
			}
		}

		char buf[32];
		int blen = snprintf(buf, sizeof(buf), "BLE: invalid code attempt\n");
		cdc_tx_poll((uint8_t *)buf, blen, 10);
		return -5;
	}

	// Authorized path — log transfer progress over CDC
	{
		char buf[48];
		int blen = snprintf(buf, sizeof(buf), "BLE: rx packet c=%d len=%d\n", c, len);
		cdc_tx_poll((uint8_t *)buf, blen, 10);
	}

	if (c == 0) {
		if (memcmp(val, "wang", 5)) {
			char buf[32];
			int blen = snprintf(buf, sizeof(buf), "BLE: not a header\n");
			cdc_tx_poll((uint8_t *)buf, blen, 10);
			return -2;
		} else {
			free(data);
			data = malloc(sizeof(data_legacy_t));
			if (!data) {
				char buf[32];
				int blen = snprintf(buf, sizeof(buf), "BLE: malloc failed\n");
				cdc_tx_poll((uint8_t *)buf, blen, 10);
				return -3;
			}
		}
	} else {
		if (!memcmp(val, "wang", 5)) {
			free(data);
			c = 0;
			data = malloc(sizeof(data_legacy_t));
			if (!data) {
				char buf[32];
				int blen = snprintf(buf, sizeof(buf), "BLE: malloc failed\n");
				cdc_tx_poll((uint8_t *)buf, blen, 10);
				return -3;
			}
		}
	}

	if (!data) {
		// Fuellpakete nach dem Ende (badge.py/Apps runden auf 64 B auf).
		// Upstream schrieb sie ueber den NULL-Zeiger in den Speicher
		c++;
		return 0;
	}
	// Ab c = 2 ist der Puffer genau data_len gross, das letzte Paket ragt
	// sonst darueber hinaus (upstream: Heap-Ueberlauf um bis zu 15 B)
	uint16_t n_copy = len;
	if (c >= 2 && (uint32_t)(c + 1) * len > data_len)
		n_copy = data_len > c * len ? data_len - c * len : 0;
	memcpy(data + c * len, val, n_copy);

	if (c == 1) {
		data_legacy_t *d = (data_legacy_t *)data;
		n = bigendian16_sum(d->sizes, 8);
		data_len = LEGACY_HEADER_SIZE + LED_ROWS * n;
		char buf[48];
		int blen = snprintf(buf, sizeof(buf), "BLE: data_len=%d\n", data_len);
		cdc_tx_poll((uint8_t *)buf, blen, 10);
		data = realloc(data, data_len);
		if (!data) {
			char buf2[32];
			int blen2 = snprintf(buf2, sizeof(buf2), "BLE: realloc failed\n");
			cdc_tx_poll((uint8_t *)buf2, blen2, 10);
			return -3;
		}
	}

	if (c >= 1)
		legacy_rx_progress(min((uint32_t)(c + 1) * LEGACY_TRANSFER_WIDTH,
					data_len), data_len);

	if (c > 2 && ((c+1) * LEGACY_TRANSFER_WIDTH) >= data_len) {
		char buf[32];
		int blen = snprintf(buf, sizeof(buf), "BLE: transfer complete\n");
		cdc_tx_poll((uint8_t *)buf, blen, 10);
		uint32_t t0 = TMOS_GetSystemClock();
		data_legacy_t *d = (data_legacy_t *)data;
		// Upstream stellte hier per RTC_InitTime() die RTC. Nach der RTC
		// laufen aber TMOS und der BLE-Stack, die Verbindung riss dann ab
		// (sobald noch Fuellpakete folgten). Deshalb nur die Uhr verschieben
		clock_set_time(d->timestamp[3], d->timestamp[4], d->timestamp[5]);
		data_flatSave(data, data_len);
		free(data);
		data = NULL;
		store_convert_legacy(); // ins neue Format, laeuft im Hintergrund
		legacy_rx_finished();   // "BT OFF" erst, wenn das fertig ist
		store_diag_rx_done = TMOS_GetSystemClock() - t0;
	}

	c++;
	return 0;
}

int legacy_usb_rx(uint8_t *buf, uint16_t len)
{
	static uint16_t rx_len, data_len;
	static uint8_t *data;

	PRINT("dump first 8 bytes: %02x %02x %02x %02x %02x %02x %02x %02x\n",
				buf[0], buf[1], buf[2], buf[3],
				buf[4], buf[5], buf[6], buf[7]);

	if (rx_len == 0) {
		if (memcmp(buf, "wang", 5))
			return -1;

		int init_len = len > LEGACY_HEADER_SIZE ? len : sizeof(data_legacy_t);
		init_len += MAX_PACKET_SIZE;
		data = malloc(init_len);
	}

	memcpy(data + rx_len, buf, len);
	rx_len += len;

	if (!data_len) {
		data_legacy_t *d = (data_legacy_t *)data;
		uint16_t n = bigendian16_sum(d->sizes, 8);
		data_len = LEGACY_HEADER_SIZE + LED_ROWS * n;
		data = realloc(data, data_len);
	}

	if ((rx_len > LEGACY_HEADER_SIZE) && rx_len >= data_len) {
		data_flatSave(data, data_len);
		free(data);
		store_convert_legacy();
		legacy_rx_finished();
	}
	return 0;
}

int legacy_is_authorized(void)
{
	return authorized;
}

void legacy_bypass_auth()
{
    authorized = 1;   // skip auth entirely if KEY4 is pressed
}