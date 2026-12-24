/* Neu fuer led-badge, Apache-2.0 wie die uebrige Firmware (siehe docs/firmware.md) */
#ifndef INFO_H
#define INFO_H

#define INFO_LINE_LEN 12 // 11 Zeichen der kleinen Schrift (44 Spalten) + '\0'

void info_line_batt(char *s, int mv, int percent); // "3.92V 68%"
void info_line_temp(char *s, int celsius);         // "CHIP 27C"

#endif /* INFO_H */
