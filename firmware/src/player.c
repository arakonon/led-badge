/* Neu fuer led-badge, Apache-2.0 wie die uebrige Firmware (siehe docs/firmware.md) */
#include <string.h>

#include "CH58xBLE_LIB.h"

#include "player.h"
#include "store.h"
#include "anim.h"
#include "leddrv.h"
#include "font3x5.h"

#define EVT_FRAME   (1 << 0)
#define EVT_RETRY   (1 << 1)
#define RETRY_TICKS (200000 / 625)

static tmosTaskID taskid = INVALID_TASK_ID;
static volatile uint16_t *pfb;

static struct {
	uint8_t running, paused, sequential;
	int count, cur;
	uint16_t repeat, passes;
	uint32_t t0, shown;   // Zeitbasis in TMOS-Ticks (625 us), Frames seit t0
	anim_t a;
} pl;

static void show_text(const char *l1, const char *l2)
{
	uint16_t buf[LED_COLS] = {0};
	const char *s[2] = { l1, l2 };
	for (int r = 0; r < 2; r++)
		for (int col = 0; s[r] && *s[r]; s[r]++, col += 4)
			for (int i = 0; i < 4 && col + i < LED_COLS; i++)
				buf[col + i] |= font3x5[*s[r] - ' '][i] << (r * 6);
	memcpy((void *)pfb, buf, sizeof(buf));
}

static uint32_t now(void)
{
	return TMOS_GetSystemClock();
}

static void restart_clock(void)
{
	pl.t0 = now();
	pl.shown = 0;
}

static int open_cur(void)
{
	const uint8_t *data;
	uint32_t len;
	if (store_item(pl.cur, &data, &len, &pl.repeat)
			|| anim_open(&pl.a, data, len))
		return -1;
	pl.passes = 0;
	restart_clock();
	return 0;
}

static void schedule(void)
{
	// Absolut ab t0 rechnen, sonst summieren sich Rundung und Laufzeit
	uint32_t target = pl.t0 + (uint64_t)pl.shown * pl.a.frame_us / 625;
	int32_t delta = (int32_t)(target - now());
	tmos_start_task(taskid, EVT_FRAME, delta < 1 ? 1 : delta);
}

static void step(void)
{
	if (!pl.running || pl.paused)
		return;
	if (pl.a.frame >= pl.a.frames) { // Durchlauf zu Ende
		pl.passes++;
		if (pl.sequential && pl.count > 1 && pl.passes >= pl.repeat) {
			pl.cur = (pl.cur + 1) % pl.count;
			if (open_cur()) {
				show_text("DATA ERR", "");
				return;
			}
		} else {
			restart_clock();
		}
	}
	if (anim_next(&pl.a, (uint16_t *)pfb)) {
		show_text("DATA ERR", "");
		return;
	}
	pl.shown++;
	schedule();
}

static void load(int item)
{
	tmos_stop_task(taskid, EVT_RETRY);
	tmos_stop_task(taskid, EVT_FRAME);
	if (store_busy()) {
		show_text("BUSY", "");
		tmos_start_task(taskid, EVT_RETRY, RETRY_TICKS);
		return;
	}
	pl.count = store_count();
	if (pl.count == 0) {
		show_text("NO DATA", "");
		return;
	}
	pl.sequential = item < 0 || item >= pl.count;
	pl.cur = pl.sequential ? 0 : item;
	pl.paused = 0;
	if (open_cur()) {
		show_text("DATA ERR", "");
		return;
	}
	step();
}

static int start_item;  // fuer den Neuversuch nach BUSY

void player_start(volatile uint16_t *fb, int item)
{
	pfb = fb;
	pl.running = 1;
	start_item = item;
	load(item);
}

void player_stop(void)
{
	pl.running = 0;
	tmos_stop_task(taskid, EVT_FRAME);
	tmos_stop_task(taskid, EVT_RETRY);
}

void player_next(void)
{
	if (!pl.running || pl.count == 0)
		return;
	if (pl.sequential) {
		pl.sequential = 0;
		pl.cur = 0;
	} else {
		pl.cur = (pl.cur + 1) % pl.count;
		if (pl.cur == 0)
			pl.sequential = 1;
	}
	tmos_stop_task(taskid, EVT_FRAME);
	if (open_cur()) {
		show_text("DATA ERR", "");
		return;
	}
	pl.paused = 0;
	step();
}

void player_pause(void)
{
	if (!pl.running || pl.count == 0)
		return;
	pl.paused = !pl.paused;
	if (pl.paused) {
		tmos_stop_task(taskid, EVT_FRAME);
	} else {
		// ab dem naechsten Frame weiter, Zeitbasis neu
		pl.t0 = now();
		pl.shown = 0;
		step();
	}
}

static uint16_t player_task(tmosTaskID id, uint16_t events)
{
	if (events & SYS_EVENT_MSG) {
		uint8_t *msg = tmos_msg_receive(id);
		if (msg)
			tmos_msg_deallocate(msg);
		return events ^ SYS_EVENT_MSG;
	}
	if (events & EVT_FRAME) {
		step();
		return events ^ EVT_FRAME;
	}
	if (events & EVT_RETRY) {
		if (pl.running)
			load(start_item);
		return events ^ EVT_RETRY;
	}
	return 0;
}

void player_init(void)
{
	taskid = TMOS_ProcessEventRegister(player_task);
}
