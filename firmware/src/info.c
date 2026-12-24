/* Neu fuer led-badge, Apache-2.0 wie die uebrige Firmware (siehe docs/firmware.md) */
/* Textzeilen fuer den Menuepunkt INFO. Ohne snprintf und Gleitkomma, beides
 * zieht mehrere KB in die Firmware. Host-Test: tools/hosttest/run_info_test.sh */
#include "info.h"

static int clamp(int v, int lo, int hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

// v = 0..999 ohne fuehrende Nullen
static char *put_num(char *s, int v)
{
	if (v >= 100)
		*s++ = '0' + v / 100;
	if (v >= 10)
		*s++ = '0' + v / 10 % 10;
	*s++ = '0' + v % 10;
	return s;
}

void info_line_batt(char *s, int mv, int percent)
{
	int cv = clamp((mv + 5) / 10, 0, 999); // auf 10 mV gerundet

	*s++ = '0' + cv / 100;
	*s++ = '.';
	*s++ = '0' + cv / 10 % 10;
	*s++ = '0' + cv % 10;
	*s++ = 'V';
	*s++ = ' ';
	s = put_num(s, clamp(percent, 0, 100)); // ohne Akku ist percent negativ
	*s++ = '%';
	*s = '\0';
}

void info_line_temp(char *s, int celsius)
{
	const char *label = "CHIP ";

	while (*label)
		*s++ = *label++;
	celsius = clamp(celsius, -99, 999);
	if (celsius < 0) {
		*s++ = '-';
		celsius = -celsius;
	}
	s = put_num(s, celsius);
	*s++ = 'C';
	*s = '\0';
}
