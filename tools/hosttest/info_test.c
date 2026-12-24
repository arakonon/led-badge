/* Host-Test für src/info.c (Textzeilen der INFO-Anzeige), Aufruf: tools/hosttest/run_info_test.sh */
#include <stdio.h>
#include <string.h>
#include "info.h"

static int bad, count;

static void check(const char *was, const char *got, const char *want)
{
	count++;
	if (strcmp(got, want)) {
		printf("FEHLER %s: \"%s\" statt \"%s\"\n", was, got, want);
		bad++;
	}
}

static void batt(int mv, int percent, const char *want)
{
	char s[INFO_LINE_LEN];
	info_line_batt(s, mv, percent);
	check("batt", s, want);
}

static void temp(int celsius, const char *want)
{
	char s[INFO_LINE_LEN];
	info_line_temp(s, celsius);
	check("temp", s, want);
}

int main(void)
{
	batt(3920, 68, "3.92V 68%");
	batt(4200, 100, "4.20V 100%");
	batt(3300, 0, "3.30V 0%");
	batt(3005, 5, "3.01V 5%");    // auf 10 mV gerundet
	batt(3994, 77, "3.99V 77%");
	batt(3995, 77, "4.00V 77%");  // Übertrag in die Volt
	batt(0, -366, "0.00V 0%");    // kein Akku: batt_raw2percent() wird negativ
	batt(-5, -1, "0.00V 0%");
	batt(99999, 100, "9.99V 100%");
	temp(27, "CHIP 27C");
	temp(0, "CHIP 0C");
	temp(-7, "CHIP -7C");
	temp(105, "CHIP 105C");
	temp(-40, "CHIP -40C");
	temp(5000, "CHIP 999C");      // Unsinnswerte sprengen die Zeile nicht
	temp(-5000, "CHIP -99C");

	/* jede Kombination muss in 44 Spalten passen (4 je Zeichen) */
	for (int mv = -100; mv < 12000; mv += 7)
		for (int p = -400; p <= 100; p += 25) {
			char s[INFO_LINE_LEN + 4];
			memset(s, 0x55, sizeof(s));
			info_line_batt(s, mv, p);
			count++;
			if (strlen(s) * 4 > 44 || s[INFO_LINE_LEN] != 0x55) {
				printf("FEHLER Breite: mv=%d p=%d \"%s\"\n", mv, p, s);
				bad++;
			}
		}
	printf("info_test: %d Pruefungen, %d Fehler\n", count, bad);
	return bad != 0;
}
