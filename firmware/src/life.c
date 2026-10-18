/* Neu fuer led-badge, Apache-2.0 wie die uebrige Firmware (siehe docs/firmware.md) */
/* Conways Game of Life zum Zuschauen (GAMES -> LIFE).
 * Spielfeld 44x11, die Raender sind verbunden (Torus). Startet mit einem
 * Zufallsmuster. Bleibt es stehen oder wiederholt es sich, faellt nach ca. 1 s
 * ein kleiner Zufallsfleck ins Bild ("Regen") und stoesst es wieder an. Nach
 * DROPS_PER_ROUND Flecken oder wenn alles ausgestorben ist, laeuft der
 * Endzustand noch ca. 3 s und es beginnt ein neues Feld. Erkennung ueber einen
 * Hash je Generation: kurze Perioden sofort (letzte HIST_LEN Hashes), lange
 * (z. B. Gleiter, die ums Feld laufen) nach Brent.
 * KEY1 kurz = Pause, KEY2 kurz = neues Muster, KEY1 lang = Tempo (200 ms nach
 * dem Einschalten, bleibt bis zum Ausschalten, wird kurz angezeigt),
 * KEY2 lang = zurueck ins Menue */
#include "life.h"
#include "leddrv.h"
#include "CH58xBLE_LIB.h"
#if HW_KEY_COUNT == 4
#include "auxbtn.h"
#endif
#include "button.h"
#include "font3x5.h"
#include "CH58x_common.h"
#include <string.h>
#include <stdlib.h>

#define EVT_STEP        (1 << 0)
#define EVT_RESHOW      (1 << 1)  // Tempoanzeige wieder durch das Feld ersetzen
#define MS_TO_TMOS(ms)  ((uint32_t)(ms) * 1000 / 625)

#define DENSITY_PCT     35      // Anteil lebender Zellen beim Start
#define END_HOLD_MS     3000    // so lange laeuft ein Zyklus vor neuem Feld noch
#define DROP_HOLD_MS    1000    // so lange laeuft ein Zyklus vor einem Fleck noch
#define DROP_SIZE       6       // Fleck DROP_SIZE x DROP_SIZE, halb belegt
#define DROPS_PER_ROUND 5
#define SPEED_SHOW_MS   700     // Anzeige des Tempos nach KEY1 lang
#define HIST_LEN        16      // Perioden bis hierhin werden sofort erkannt
#define ALL_ROWS        ((1u << LED_ROWS) - 1)

static const uint16_t speeds_ms[] = { 50, 100, 200, 400 };
static const char *speed_txt[] = { "50MS", "100MS", "200MS", "400MS" };
#define SPEED_COUNT     (sizeof(speeds_ms) / sizeof(speeds_ms[0]))
#define SPEED_DEFAULT   2

static tmosTaskID life_taskid = INVALID_TASK_ID;
static uint16_t  *life_fb;
static uint16_t   cells[LED_COLS];
static int        speed = SPEED_DEFAULT;
static int        paused;

// Zykluserkennung: letzte Hashes (Ring) und Brent, dessen Vergleichswert
// nach 1, 2, 4, ... Schritten neu gesetzt wird
static uint32_t   hist[HIST_LEN];
static int        hist_pos;
static uint32_t   cyc_ref;
static uint16_t   cyc_power, cyc_lam;
static int        end_left; // > 0: Zyklus erkannt, noch so viele Generationen
static int        end_drop; // danach Fleck statt neuem Feld
static int        drops;    // Flecken seit dem letzten neuen Feld

extern void return_to_menu(void);

static uint32_t hash_cells(void)
{
	uint32_t h = 2166136261u; // FNV-1a
	for (int x = 0; x < LED_COLS; x++) {
		h = (h ^ (cells[x] & 0xff)) * 16777619u;
		h = (h ^ (cells[x] >> 8)) * 16777619u;
	}
	return h;
}

static void show(void)
{
	memcpy(life_fb, cells, sizeof(cells));
}

static void cycle_reset(void)
{
	cyc_ref = hash_cells();
	for (int i = 0; i < HIST_LEN; i++)
		hist[i] = cyc_ref;
	hist_pos = 0;
	cyc_power = 1;
	cyc_lam = 0;
	end_left = 0;
}

static void randomize(void)
{
	for (int x = 0; x < LED_COLS; x++) {
		uint16_t col = 0;
		for (int y = 0; y < LED_ROWS; y++)
			if (rand() % 100 < DENSITY_PCT)
				col |= 1u << y;
		cells[x] = col;
	}
	drops = 0;
	cycle_reset();
	show();
}

// Zufallsfleck an zufaelliger Stelle, ersetzt das Feld dort
static void drop(void)
{
	int ox = rand() % LED_COLS, oy = rand() % LED_ROWS;

	for (int x = 0; x < DROP_SIZE; x++) {
		uint16_t *col = &cells[(ox + x) % LED_COLS];
		for (int y = 0; y < DROP_SIZE; y++) {
			uint16_t bit = 1u << ((oy + y) % LED_ROWS);
			if (rand() & 1)
				*col |= bit;
			else
				*col &= ~bit;
		}
	}
	drops++;
	cycle_reset();
	show();
}

static int alive(void)
{
	for (int x = 0; x < LED_COLS; x++)
		if (cells[x])
			return 1;
	return 0;
}

// Zeile y einer Spalte, oben und unten verbunden
static inline int cell(uint16_t col, int y)
{
	if (y < 0)
		y += LED_ROWS;
	else if (y >= LED_ROWS)
		y -= LED_ROWS;
	return (col >> y) & 1;
}

static void step(void)
{
	uint16_t next[LED_COLS];

	for (int x = 0; x < LED_COLS; x++) {
		uint16_t l = cells[x == 0 ? LED_COLS - 1 : x - 1];
		uint16_t c = cells[x];
		uint16_t r = cells[x == LED_COLS - 1 ? 0 : x + 1];
		uint16_t col = 0;

		for (int y = 0; y < LED_ROWS; y++) {
			int n = cell(l, y - 1) + cell(l, y) + cell(l, y + 1)
			      + cell(c, y - 1)              + cell(c, y + 1)
			      + cell(r, y - 1) + cell(r, y) + cell(r, y + 1);
			if (n == 3 || (n == 2 && cell(c, y)))
				col |= 1u << y;
		}
		next[x] = col & ALL_ROWS;
	}
	memcpy(cells, next, sizeof(cells));
}

static void check_cycle(void)
{
	uint32_t h = hash_cells();
	int found = (h == cyc_ref);

	for (int i = 0; i < HIST_LEN && !found; i++)
		found = (h == hist[i]);
	hist[hist_pos] = h;
	hist_pos = (hist_pos + 1) % HIST_LEN;

	if (found) {
		end_drop = drops < DROPS_PER_ROUND && alive();
		end_left = (end_drop ? DROP_HOLD_MS : END_HOLD_MS) / speeds_ms[speed];
		return;
	}
	if (++cyc_lam == cyc_power) {
		cyc_ref = h;
		cyc_power <<= 1;
		cyc_lam = 0;
	}
}

static uint16_t life_task(tmosTaskID id, uint16_t events)
{
	if (events & EVT_STEP) {
		if (end_left > 0) {
			if (--end_left == 0) {
				if (end_drop)
					drop();
				else
					randomize();
			} else {
				step();
				show();
			}
		} else {
			step();
			show();
			check_cycle();
		}
		tmos_start_task(life_taskid, EVT_STEP, MS_TO_TMOS(speeds_ms[speed]));
		return events ^ EVT_STEP;
	}
	if (events & EVT_RESHOW) {
		show();
		if (!paused)
			tmos_start_task(life_taskid, EVT_STEP, MS_TO_TMOS(speeds_ms[speed]));
		return events ^ EVT_RESHOW;
	}
	return 0;
}

static void on_pause(void)
{
	tmos_stop_task(life_taskid, EVT_RESHOW);
	show();
	paused = !paused;
	if (paused)
		tmos_stop_task(life_taskid, EVT_STEP);
	else
		tmos_start_task(life_taskid, EVT_STEP, MS_TO_TMOS(speeds_ms[speed]));
}

static void on_new(void)
{
	randomize();
}

static void puts_center(const char *s)
{
	int len = strlen(s);
	int col = (LED_COLS - len * 4 + 1) / 2;

	memset(life_fb, 0, LED_COLS * sizeof(uint16_t));
	for (; *s; s++, col += 4)
		for (int i = 0; i < 4 && col + i < LED_COLS; i++)
			life_fb[col + i] |= font3x5[*s - ' '][i] << 3;
}

static void on_speed(void)
{
	speed = (speed + 1) % SPEED_COUNT;
	tmos_stop_task(life_taskid, EVT_STEP);
	puts_center(speed_txt[speed]);
	tmos_start_task(life_taskid, EVT_RESHOW, MS_TO_TMOS(SPEED_SHOW_MS));
}

static void on_back(void)
{
	tmos_stop_task(life_taskid, EVT_STEP);
	tmos_stop_task(life_taskid, EVT_RESHOW);
	return_to_menu();
}

void life_init(void)
{
	life_taskid = TMOS_ProcessEventRegister(life_task);
}

void life_start(uint16_t *fb)
{
	life_fb = fb;
	paused = 0;

	uint16_t yr, mo, dy, hr, mn, sc;
	RTC_GetTime(&yr, &mo, &dy, &hr, &mn, &sc);
	srand(hr * 3600 + mn * 60 + sc + TMOS_GetSystemClock());
	randomize();

	btn_onOnePress(KEY1, on_pause);
	btn_onOnePress(KEY2, on_new);
	btn_onLongPress(KEY1, on_speed);
	btn_onLongPress(KEY2, on_back);
#if HW_KEY_COUNT == 4
	auxbtn_onOnePress(KEY3, on_speed);
	auxbtn_onOnePress(KEY4, on_back);
#endif

	tmos_start_task(life_taskid, EVT_STEP, MS_TO_TMOS(speeds_ms[speed]));
}
