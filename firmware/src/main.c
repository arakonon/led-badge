/* Geaendert fuer led-badge, Liste der Aenderungen: docs/firmware.md */
#include "CH58x_common.h"
#include "CH58x_sys.h"
#include "CH58xBLE_LIB.h"

#include "leddrv.h"
#include "button.h"
#include "bmlist.h"
#include "resource.h"
#include "animation.h"
#include "font.h"
#include "font3x5.h"
#if HW_KEY_COUNT == 4
#include "auxbtn.h"
#endif
#include "game.h"
#include "flappy.h"
#include "pong.h"
#include "life.h"
#ifdef FLASHTEST
#include "flashtest.h"
#endif
#include "player.h"
#include "store.h"
#include "anim.h"
#include "res/default_sprites.h"

#include "power.h"
#include "info.h"
#include "data.h"
#include "config.h"
#include "debug.h"

#include "ble/setup.h"
#include "ble/profile.h"

#include "usb/usb.h"
#include "legacyctrl.h"

#define NEXT_STATE(v, min, max) \
				(v)++; \
				if ((v) >= (max)) \
					(v) = (min)

enum MODES {
	MENU = 0,
    NORMAL,
    DOWNLOAD,
	GAME,
	POWER_OFF,
    MODES_COUNT,
};

static int menu_cursor=0;
#define MENU_ITEMS_COUNT 7
static const char *menu_labels[] = {
	"ANIMATION",
	"BT-PAIRING",
	"GAMES",
	"STOPWATCH",
	"SETTINGS",
	"INFO",
	"OFF"
};
#define MENU_IDX_ANIMATION 0
#define MENU_IDX_BLE       1
#define MENU_IDX_GAMES     2
#define MENU_IDX_STOPWATCH 3
#define MENU_IDX_SETTINGS  4
#define MENU_IDX_INFO      5
#define MENU_IDX_OFF       6

#define SCAN_BOOTLD_BTN_SPEED_T         (200000) // uS
#define UPLOAD_TICK_T         (200000) // uS

#define UPLOAD_TICK         (1 << 0)
#define SCAN_BOOTLD_BTN     (1 << 3)
#define BLE_NEXT_STEP       (1 << 4)
#define STOPWATCH_TICK  	(1 << 6)
#define BLE_OFF_DONE 		(1 << 7)
#define SOURCE_TICK         (1 << 8)
#define LIST_TICK           (1 << 9)
#define INFO_TICK           (1 << 10)

typedef enum {
    SW_STOPPED,
    SW_RUNNING,
} sw_state_t;

static sw_state_t sw_state = SW_STOPPED;
static uint32_t sw_centiseconds = 0;

static tmosTaskID common_taskid = INVALID_TASK_ID ;

volatile uint16_t fb[LED_COLS] = {0};
volatile int mode;

__HIGH_CODE

static void mode_setup_normal();
static void disp_menu();
static void menu_up();
static void menu_down();
static void enter_stopwatch();
static void disp_stopwatch();
static void enter_info();
static void disp_info();
void return_to_menu();
static void enter_games_submenu(void);
static void enter_security_submenu();
static void enter_settings_submenu();
static void bt_pairing_bypass();
static void source_step();
static void enter_animation(void);
static void enter_anim_list(void);
static void list_step(void);

void play_splash(xbm_t *xbm, int col, int row, int spT)
{
	while (ani_xbm_scrollup_pad(xbm, 11, 11, 11, fb, 0, 0) != 0) {
		DelayMs(spT);
	}
}

static void disp_upload();
static void progress_end();

static uint16_t common_tasks(tmosTaskID task_id, uint16_t events)
{
	if(events & SYS_EVENT_MSG) {
		uint8 *pMsg = tmos_msg_receive(common_taskid);
		if(pMsg != NULL)
		{
			tmos_msg_deallocate(pMsg);
		}
		return (events ^ SYS_EVENT_MSG);
	}

	if (events & UPLOAD_TICK) {
		disp_upload();
		return events ^ UPLOAD_TICK;
	}

	if (events & SCAN_BOOTLD_BTN) {
		static uint32_t hold;
		hold = isPressed(KEY2) ? hold + 1 : 0;
		if (hold > 10) {
			reset_jump();
		}

		return events ^ SCAN_BOOTLD_BTN;
	}

	if (events & BLE_NEXT_STEP) {
		ani_xbm_next_frame(&bluetooth, fb, 10, 0);

		return events ^ BLE_NEXT_STEP;
	}
	
	if (events & STOPWATCH_TICK) {
		sw_centiseconds++;
		disp_stopwatch();
		return events ^ STOPWATCH_TICK;
	}

	if (events & SOURCE_TICK) {
		source_step();
		return events ^ SOURCE_TICK;
	}

	if (events & LIST_TICK) {
		list_step();
		return events ^ LIST_TICK;
	}

	if (events & INFO_TICK) {
		disp_info();
		return events ^ INFO_TICK;
	}

	if (events & BLE_OFF_DONE) {
		ble_disable_advertise();
		return_to_menu();
		return events ^ BLE_OFF_DONE;
	}

	return 0;
}

void ble_setup()
{
	ble_hardwareInit();
	tmos_clockInit();

	peripheral_init();

	if (! badge_cfg.ble_always_on) {
		ble_disable_advertise();
	}

	devInfo_registerService();
	legacy_registerService();
	batt_registerService();
	ng_registerService();
	upload_registerService();
#ifdef FLASHTEST
	bletest_registerService();
#endif
}

static void spawn_tasks()
{
	common_taskid = TMOS_ProcessEventRegister(common_tasks);

	tmos_start_reload_task(common_taskid, SCAN_BOOTLD_BTN,
				SCAN_BOOTLD_BTN_SPEED_T / 625);
}

static void start_ble_animation()
{
	player_stop();
	memset(fb, 0, sizeof(fb));

	tmos_start_reload_task(common_taskid, BLE_NEXT_STEP, 500000 / 625);
}

static int play_item = -1; // ANIMATION: -1 = alle, sonst nur dieser Eintrag

static void start_normal_animation()
{
	tmos_stop_task(common_taskid, BLE_NEXT_STEP);
	player_start(fb, play_item);
}

static void resume_from_streaming()
{
	if (badge_cfg.ble_always_on) {
		start_normal_animation();
	} else {
		start_ble_animation();
	}
}

static void stop_all_animation()
{
	player_stop();
	tmos_stop_task(common_taskid, UPLOAD_TICK);
	tmos_stop_task(common_taskid, BLE_NEXT_STEP);
	tmos_stop_task(common_taskid, SOURCE_TICK);
	tmos_stop_task(common_taskid, LIST_TICK);
	tmos_stop_task(common_taskid, INFO_TICK);
	memset(fb, 0, sizeof(fb));
}

int streaming_enabled;

uint8_t streaming_setting(uint8_t *params, uint16_t len)
{
	if (params[0] == 0x00) { // enter streaming mode
		stop_all_animation();
		streaming_enabled = 1;
	} else if (params[0] == 0x01) { // return to normal mode
		resume_from_streaming();
		streaming_enabled = 0;
	}
	return 0;
}

uint8_t stream_bitmap(uint8_t *params, uint16_t len)
{
	if (! streaming_enabled) {
		return -1;
	}

	tmos_memcpy(fb, params, min(LED_COLS * 2, len));
	return 0;
}

static void debug_init()
{
	GPIOA_SetBits(GPIO_Pin_9);
	GPIOA_ModeCfg(GPIO_Pin_8, GPIO_ModeIN_PU);
	GPIOA_ModeCfg(GPIO_Pin_9, GPIO_ModeOut_PP_5mA);
	UART1_DefInit();
	UART1_BaudRateCfg(921600);
}

static void disp_bat_stt(int bat_percent, int col, int row)
{
	if (bat_percent < 0) {
		xbm2fb(&batwarn_xbm, fb, col, row);
		return;
	}

	xbm2fb(&bat_xbm, fb, col, row);
	bat_percent /= 10;
	for (int i=1; i <= bat_percent; i++) {
		fb[col + i] = fb[col];
	}
}

static void fb_putchar(char c, int col, int row)
{
	for (int i=0; i < 6; i++) {
		if (col + i < 0) continue;
		if (col + i >= LED_COLS) break;
		fb[col + i] = (fb[col + i] & ~(0x7f << row))
				| (font5x7[c - ' '][i] << row);
	}
}

static void fb_puts(char *s, int len, int col, int row)
{
	while (*s && len--) {
		fb_putchar(*s, col, row);
		col += 6;
		s++;
	}
}

static void fb_putchar_small(char c, int col, int row)
{
    for (int i = 0; i < 4; i++) {
        if (col + i >= LED_COLS) break;
        fb[col + i] = (fb[col + i] & ~(0x1f << row)) | (font3x5[c - ' '][i] << row);
    }
}

static void fb_puts_small(char *s, int len, int col, int row)
{
    while (*s && len--) {
        fb_putchar_small(*s, col, row);
        col += 4;
        s++;
    }
}

static void disp_auth_code(uint16_t code)
{
	memset(fb, 0, sizeof(fb));
	char buf[5];
	buf[0] = '0' + (code / 1000) % 10;
	buf[1] = '0' + (code / 100)  % 10;
	buf[2] = '0' + (code / 10)   % 10;
	buf[3] = '0' + (code)        % 10;
	buf[4] = '\0';
	fb_puts(buf, 4, 8, 2);   // centered on 44-col display, row 2
}

static void disp_menu()
{
    memset(fb, 0, sizeof(fb));

    int page = menu_cursor / 2;
    int item0 = page * 2;
    int item1 = page * 2 + 1;

    // top item
    if (menu_cursor == item0)
        fb_putchar_small('>', 0, 0);
    fb_puts_small((char *)menu_labels[item0],
                  strlen(menu_labels[item0]), 4, 0);

    // bottom item
    if (item1 < MENU_ITEMS_COUNT) {
        if (menu_cursor == item1)
            fb_putchar_small('>', 0, 6);
        fb_puts_small((char *)menu_labels[item1],
                      strlen(menu_labels[item1]), 4, 6);
    }
#ifdef DRVTEST
    fb_putchar_small('1' + led_drvtest_mode, 40, 0);
#endif
}

static void menu_up(){
	menu_cursor--;
    if (menu_cursor < 0) menu_cursor = MENU_ITEMS_COUNT - 1;
    disp_menu();
}

static void menu_down(){
	menu_cursor++;
	if(menu_cursor > MENU_ITEMS_COUNT - 1) menu_cursor = 0;
	disp_menu();
}

static void menu_select(){
#ifdef DRVTEST
    // Diagnose: KEY1 lang schaltet die Treibervariante weiter
    led_drvtest_mode = (led_drvtest_mode + 1) % DRVTEST_MODES;
    TMR0_TimerInit((FREQ_SYS / 2000) / (led_drvtest_mode == 4 ? 2 : 6));
    disp_menu();
    return;
#endif
    switch (menu_cursor) {
        case MENU_IDX_ANIMATION:
            enter_animation();
            break;
        case MENU_IDX_BLE:
			mode = DOWNLOAD;
			btn_onOnePress(KEY2, NULL);
			btn_onLongPress(KEY1, NULL);
			btn_onLongPress(KEY2, return_to_menu);
			if (badge_cfg.ble_security) {
				uint16_t auth_code = tmos_rand() % 10000;
				legacy_set_auth_code(auth_code);
				ble_enable_advertise();
		#if HW_KEY_COUNT == 4
				auxbtn_onOnePress(KEY4, bt_pairing_bypass);
		#else
				btn_onLongPress(KEY1, bt_pairing_bypass);
		#endif
				disp_auth_code(auth_code);
			} else {
				ble_enable_advertise();
				start_ble_animation();
		#if HW_KEY_COUNT == 4
				auxbtn_onOnePress(KEY4, return_to_menu);
		#else
				btn_onLongPress(KEY1, return_to_menu);
		#endif
			}
			break;
        case MENU_IDX_GAMES:
            enter_games_submenu();
            break;
        case MENU_IDX_STOPWATCH:
            enter_stopwatch();
            break;
        case MENU_IDX_SETTINGS:
            enter_settings_submenu();
            break;
        case MENU_IDX_INFO:
            enter_info();
            break;
        case MENU_IDX_OFF:
            mode = POWER_OFF;
            memset(fb, 0, sizeof(fb));
            // Bei 2 Tasten wird per KEY1 lang ausgewaehlt, KEY1 ist hier noch
            // gedrueckt. Prellen beim Loslassen wuerde sonst sofort wecken (#203)
            while (isPressed(KEY1))
                DelayMs(10);
            DelayMs(50);
            poweroff();
            break;
    }
}

static void disp_stopwatch()
{
    uint32_t cs = sw_centiseconds;
    uint32_t minutes = cs / 6000;
    uint32_t seconds = (cs % 6000) / 100;
    uint32_t centis  = cs % 100;

    char buf[8];
    buf[0] = '0' + minutes % 10;  // M:SS:cs - to be able to fit it on the badge at the usual font size 5x7
    buf[1] = ':';
    buf[2] = '0' + seconds / 10;
    buf[3] = '0' + seconds % 10;
    buf[4] = ':';
    buf[5] = '0' + centis / 10;
    buf[6] = '0' + centis % 10;
    buf[7] = '\0';

    memset(fb, 0, sizeof(fb));
    fb_puts(buf, 7, 2, 2);  
}

static void sw_startstop()
{
    if (sw_state == SW_STOPPED) {
        sw_state = SW_RUNNING;
        tmos_start_reload_task(common_taskid, STOPWATCH_TICK, 10000 / 625);
    } else {
        sw_state = SW_STOPPED;
        tmos_stop_task(common_taskid, STOPWATCH_TICK);
    }
}

static void sw_reset()
{
    sw_centiseconds = 0;
    disp_stopwatch();
}

/* STOPWATCH (frueher unter CLOCK MODE): KEY1 kurz = Start/Stopp, KEY2 kurz =
 * auf 0, KEY2 lang zurueck (stoppt sie in return_to_menu) */
static void enter_stopwatch()
{
    stop_all_animation();
    sw_state = SW_STOPPED;
    sw_centiseconds = 0;
    disp_stopwatch();
    btn_onOnePress(KEY1, sw_startstop);
    btn_onOnePress(KEY2, sw_reset);
    btn_onLongPress(KEY1, NULL);
    btn_onLongPress(KEY2, return_to_menu);
#if HW_KEY_COUNT == 4
    auxbtn_onOnePress(KEY3, NULL);
    auxbtn_onOnePress(KEY4, return_to_menu);
#endif
}

/* INFO: Akkuspannung und Chiptemperatur, jede Sekunde neu. KEY2 lang (KEY4)
 * zurueck, return_to_menu() stoppt den Takt ueber stop_all_animation() */
static void disp_info()
{
    char batt[INFO_LINE_LEN], temp[INFO_LINE_LEN];
    int raw = batt_raw();

    // erst messen, dann zeichnen, sonst flackert die Anzeige
    info_line_batt(batt, batt_raw2mv(raw), batt_raw2percent(raw));
    info_line_temp(temp, chip_temperature());
    memset(fb, 0, sizeof(fb));
    fb_puts_small(batt, INFO_LINE_LEN, 0, 0);
    fb_puts_small(temp, INFO_LINE_LEN, 0, 6);
}

static void enter_info()
{
    stop_all_animation();
    btn_onOnePress(KEY1, NULL);
    btn_onOnePress(KEY2, NULL);
    btn_onLongPress(KEY1, NULL);
    btn_onLongPress(KEY2, return_to_menu);
#if HW_KEY_COUNT == 4
    auxbtn_onOnePress(KEY3, NULL);
    auxbtn_onOnePress(KEY4, return_to_menu);
#endif
    disp_info();
    tmos_start_reload_task(common_taskid, INFO_TICK, 1000000 / 625);
}

/* Untermenues: KEY_UP/KEY_DOWN bewegen den Cursor, ohne Umlauf */
static int *nav_sel;
static int nav_count;
static void (*nav_disp)(void);

static void nav_up()
{
    if (*nav_sel > 0)
        (*nav_sel)--;
    nav_disp();
}

static void nav_down()
{
    if (*nav_sel < nav_count - 1)
        (*nav_sel)++;
    nav_disp();
}

static void nav_bind(int *sel, int count, void (*disp)(void))
{
    nav_sel = sel;
    nav_count = count;
    nav_disp = disp;
    btn_onOnePress(KEY_UP, nav_up);
    btn_onOnePress(KEY_DOWN, nav_down);
}

static int security_submenu_sel = 0;  // 0 = ENABLE, 1 = DISABLE 

static void disp_security_submenu()
{
    memset(fb, 0, sizeof(fb));
    if (security_submenu_sel == 0)
        fb_putchar_small('>', 0, 0);
    else
        fb_putchar_small('>', 0, 6);

    fb_puts_small("ENABLE", 6, 4, 0);
    fb_puts_small("DISABLE", 7, 4, 6);
}

static void security_submenu_select()
{
    badge_cfg.ble_security = (security_submenu_sel == 0) ? 1 : 0;
    cfg_writeflash_def(&badge_cfg);
    enter_settings_submenu();
}

/* SETTINGS: 0 = Helligkeit, 1 = Security (PIN fuer Bluetooth-Uploads),
 * 2 = Tastenrichtung, 3 = Link zum Quellcode */
#define SETTINGS_COUNT 4
static int settings_sel = 0;

static void disp_settings_submenu()
{
    static const char *labels[] = { "BRIGHTNESS", "SECURITY", "KEYS", "SOURCE" };
    int item0 = settings_sel / 2 * 2;

    memset(fb, 0, sizeof(fb));
    fb_putchar_small('>', 0, settings_sel == item0 ? 0 : 6);
    fb_puts_small((char *)labels[item0], strlen(labels[item0]), 4, 0);
    if (item0 + 1 < SETTINGS_COUNT)
        fb_puts_small((char *)labels[item0 + 1],
                      strlen(labels[item0 + 1]), 4, 6);
}

/* KEYS: die Taste kurz druecken, die hoch/heller sein soll. Je nach Badge
 * liegt KEY1 am Gehaeuse oben oder unten. KEY2 lang (KEY4) bricht ab */
static void keys_set(int swap)
{
    if (badge_cfg.key_swap != swap) {
        badge_cfg.key_swap = swap;
        cfg_writeflash_def(&badge_cfg);
    }
    enter_settings_submenu();
}

static void keys_up_key1()
{
    keys_set(0);
}

static void keys_up_key2()
{
    keys_set(1);
}

static void enter_keys()
{
    btn_onOnePress(KEY1, keys_up_key1);
    btn_onOnePress(KEY2, keys_up_key2);
#if HW_KEY_COUNT == 4
    auxbtn_onOnePress(KEY3, NULL);
    auxbtn_onOnePress(KEY4, enter_settings_submenu);
#else
    btn_onLongPress(KEY1, NULL);
    btn_onLongPress(KEY2, enter_settings_submenu);
#endif
    memset(fb, 0, sizeof(fb));
    fb_puts_small("PRESS THE", 9, 0, 0);
    fb_puts_small("UP KEY", 6, 0, 6);
}

/* SOURCE: Link zum Repo als Lauftext, KEY2 lang (KEY4) zurueck */
#ifndef SOURCE_URL
#define SOURCE_URL "github.com/arakonon/led-badge"
#endif
static int source_pos;

static void source_step()
{
    static const char url[] = SOURCE_URL;
    int width = (sizeof(url) - 1) * 6;

    memset(fb, 0, sizeof(fb));
    for (int k = 0; url[k]; k++)
        fb_putchar(url[k], LED_COLS - source_pos + k * 6, 2);
    if (++source_pos > LED_COLS + width)
        source_pos = 0;
}

static void enter_source()
{
    btn_onOnePress(KEY_UP, NULL);
    btn_onOnePress(KEY_DOWN, NULL);
#if HW_KEY_COUNT == 4
    auxbtn_onOnePress(KEY3, NULL);
    auxbtn_onOnePress(KEY4, enter_settings_submenu);
#else
    btn_onLongPress(KEY1, NULL);
    btn_onLongPress(KEY2, enter_settings_submenu);
#endif
    source_pos = 0;
    source_step();
    tmos_start_reload_task(common_taskid, SOURCE_TICK, 40000 / 625);
}

/* Helligkeit: badge_cfg.led_brightness 0..3 = 25..100 % Leuchtdauer (wie
 * upstream), 4 und 5 = noch dunkler (12 % und 5 %, siehe TMR0_IRQHandler).
 * Wirkt sofort. KEY1 lang speichert, KEY2 lang verwirft */
static const uint8_t bright_order[] = { 5, 4, 0, 1, 2, 3 }; // dunkel -> hell
static const char *bright_pct[] = { "5%", "12%", "25%", "50%", "75%", "100%" };
#define BRIGHT_STEPS (sizeof(bright_order))
static uint8_t brightness_saved;

static int bright_step()
{
    for (int k = 0; k < (int)BRIGHT_STEPS; k++)
        if (bright_order[k] == badge_cfg.led_brightness)
            return k;
    return 2; // unbekannt: 25 %
}

static void disp_brightness()
{
    int k = bright_step();
    memset(fb, 0, sizeof(fb));
    fb_puts_small("BRIGHTNESS", 10, 0, 0);
    for (int s = 0; s < (int)BRIGHT_STEPS; s++) // Felder, gefuellt bis zur Stufe
        for (int x = 0; x < 3; x++)
            fb[s * 4 + x] |= (s <= k || x != 1) ? 0x1F << 6 : 0x11 << 6;
    fb_puts_small((char *)bright_pct[k], strlen(bright_pct[k]), 26, 6);
}

static void brightness_up()
{
    int k = bright_step();
    if (k < (int)BRIGHT_STEPS - 1)
        badge_cfg.led_brightness = bright_order[k + 1];
    disp_brightness();
}

static void brightness_down()
{
    int k = bright_step();
    if (k > 0)
        badge_cfg.led_brightness = bright_order[k - 1];
    disp_brightness();
}

static void brightness_save()
{
    if (badge_cfg.led_brightness != brightness_saved)
        cfg_writeflash_def(&badge_cfg);
    enter_settings_submenu();
}

static void brightness_cancel()
{
    badge_cfg.led_brightness = brightness_saved;
    enter_settings_submenu();
}

static void enter_brightness()
{
    brightness_saved = badge_cfg.led_brightness;
    badge_cfg.led_brightness = bright_order[bright_step()];
    btn_onOnePress(KEY_UP, brightness_up);
    btn_onOnePress(KEY_DOWN, brightness_down);
#if HW_KEY_COUNT == 4
    auxbtn_onOnePress(KEY3, brightness_save);
    auxbtn_onOnePress(KEY4, brightness_cancel);
#else
    btn_onLongPress(KEY1, brightness_save);
    btn_onLongPress(KEY2, brightness_cancel);
#endif
    disp_brightness();
}

static void settings_select()
{
    if (settings_sel == 0)
        enter_brightness();
    else if (settings_sel == 1)
        enter_security_submenu();
    else if (settings_sel == 2)
        enter_keys();
    else
        enter_source();
}

static void enter_settings_submenu()
{
    stop_all_animation();
    nav_bind(&settings_sel, SETTINGS_COUNT, disp_settings_submenu);
#if HW_KEY_COUNT == 4
    auxbtn_onOnePress(KEY3, settings_select);
    auxbtn_onOnePress(KEY4, return_to_menu);
#else
    btn_onLongPress(KEY1, settings_select);
    btn_onLongPress(KEY2, return_to_menu);
#endif
    disp_settings_submenu();
}

static void bt_pairing_bypass()
{
    legacy_bypass_auth();       // skip auth for this session
#if HW_KEY_COUNT == 4
    auxbtn_onOnePress(KEY4, return_to_menu);  // restore KEY4 to normal
#else
    btn_onLongPress(KEY1, return_to_menu);    // restore KEY1 long-press to normal
#endif
    start_ble_animation();      // drop PIN display, show BT animation
}

static void enter_security_submenu()
{
    stop_all_animation();
    // cursor starts on current state
    security_submenu_sel = badge_cfg.ble_security ? 0 : 1;
    nav_bind(&security_submenu_sel, 2, disp_security_submenu);
#if HW_KEY_COUNT == 4
    auxbtn_onOnePress(KEY3, security_submenu_select);  // confirm
    auxbtn_onOnePress(KEY4, enter_settings_submenu);   // cancel
#else
    btn_onLongPress(KEY1, security_submenu_select);    // confirm
    btn_onLongPress(KEY2, enter_settings_submenu);     // cancel
#endif
    disp_security_submenu();
}

// Games submenu: 0 = Life, 1 = Snake, 2 = Flappy, 3 = Pong (4/5 = Flash-/BLE-Test, 6 = ANIM)
#ifdef FLASHTEST
#define GAMES_COUNT 7
#else
#define GAMES_COUNT 4
#endif
static int games_submenu_sel = 0;

static void disp_games_submenu(void)
{
    memset(fb, 0, sizeof(fb));
    static const char *labels[] = { "LIFE", "SNAKE", "FLAPPY", "PONG", "FTEST", "BLETEST", "ANIM" };

    int page  = games_submenu_sel / 2;
    int item0 = page * 2;
    int item1 = page * 2 + 1;

    if (games_submenu_sel == item0)
        fb_putchar_small('>', 0, 0);
    fb_puts_small((char *)labels[item0], strlen(labels[item0]), 4, 0);

    if (item1 < GAMES_COUNT) {
        if (games_submenu_sel == item1)
            fb_putchar_small('>', 0, 6);
        fb_puts_small((char *)labels[item1], strlen(labels[item1]), 4, 6);
    }
}

static void games_submenu_select(void)
{
    mode = GAME;
    stop_all_animation();
    switch (games_submenu_sel) {
        case 0:
            life_start((uint16_t *)fb);
            break;
        case 1:
            game_start((uint16_t *)fb);
            break;
        case 2:
            flappy_start((uint16_t *)fb);
            break;
        case 3:
            pong_start((uint16_t *)fb);
            break;
#ifdef FLASHTEST
        case 4:
            flashtest_start((uint16_t *)fb);
            break;
        case 5:
            bletest_start((uint16_t *)fb);
            break;
        case 6:
            anim_start((uint16_t *)fb);
            break;
#endif
    }
}

static void enter_games_submenu(void)
{
    games_submenu_sel = 0;
    stop_all_animation();

    nav_bind(&games_submenu_sel, GAMES_COUNT, disp_games_submenu);
#if HW_KEY_COUNT == 4
    auxbtn_onOnePress(KEY3, games_submenu_select);
    auxbtn_onOnePress(KEY4, return_to_menu);
#else
    btn_onLongPress(KEY1, games_submenu_select);
    btn_onLongPress(KEY2, return_to_menu);
#endif

    disp_games_submenu();
}

/* ANIMATION mit mehreren Eintraegen: Auswahl ALL (alle nacheinander) oder
 * einer allein in Schleife. Namen aus dem Inhaltsverzeichnis, ohne Namen
 * "ANIM n". Ist der Name unter dem Cursor zu lang, laeuft er hin und her.
 * KEY1 lang = abspielen, KEY2 lang zurueck */
#define LIST_COLS   (LED_COLS - 4) // rechts vom Cursor
#define LIST_PAUSE  8              // Takte Stillstand an den Enden
static int list_sel;  // 0 = ALL, k = Eintrag k - 1
static int list_count;
static int list_pos;  // Takt des Lauftexts

static int list_label(int k, char *buf)
{
    if (k == 0) {
        strcpy(buf, "ALL");
        return 3;
    }
    int n = store_name(k - 1, buf);
    if (!n) {
        memcpy(buf, "ANIM ", 5);
        n = 5;
        if (k >= 10)
            buf[n++] = '0' + k / 10;
        buf[n++] = '0' + k % 10;
        buf[n] = 0;
    }
    return n;
}

// so viele Pixel ist der Name unter dem Cursor zu breit
static int list_over(void)
{
    char s[STORE_NAME_LEN + 1];
    return list_label(list_sel, s) * 4 - 1 - LIST_COLS;
}

static void disp_anim_list(void)
{
    char s[STORE_NAME_LEN + 1];
    int item0 = list_sel / 2 * 2;

    memset(fb, 0, sizeof(fb));
    fb_putchar_small('>', 0, list_sel == item0 ? 0 : 6);
    for (int r = 0; r < 2 && item0 + r < list_count; r++) {
        int n = list_label(item0 + r, s), shift = 0;
        if (item0 + r == list_sel) {
            int over = n * 4 - 1 - LIST_COLS;
            shift = list_pos - LIST_PAUSE;
            if (shift > over)
                shift = over;
            if (shift < 0)
                shift = 0;
        }
        for (int x = 0; x < LIST_COLS; x++) {
            int p = x + shift;
            if (p / 4 >= n)
                break;
            fb[4 + x] |= font3x5[s[p / 4] - ' '][p % 4] << (r * 6);
        }
    }
}

static void list_step(void)
{
    int over = list_over();
    if (over <= 0)
        return;
    if (++list_pos > over + 2 * LIST_PAUSE)
        list_pos = 0;
    disp_anim_list();
}

static void list_moved(void)
{
    list_pos = 0;
    disp_anim_list();
}

static void anim_list_select(void)
{
    stop_all_animation(); // auch LIST_TICK, sonst malt die Auswahl weiter
    play_item = list_sel - 1;
    mode = NORMAL;
    mode_setup_normal();
}

static void enter_anim_list(void)
{
    stop_all_animation();
    mode = MENU;
    list_count = store_count() + 1;
    if (list_sel >= list_count)
        list_sel = 0;
    list_pos = 0;
    nav_bind(&list_sel, list_count, list_moved);
#if HW_KEY_COUNT == 4
    auxbtn_onOnePress(KEY3, anim_list_select);
    auxbtn_onOnePress(KEY4, return_to_menu);
#else
    btn_onLongPress(KEY1, anim_list_select);
    btn_onLongPress(KEY2, return_to_menu);
#endif
    disp_anim_list();
    tmos_start_reload_task(common_taskid, LIST_TICK, 100000 / 625);
}

// Nur eine Animation (oder keine, gerade beschaeftigt): gleich abspielen
static void enter_animation(void)
{
    if (store_count() > 1) {
        enter_anim_list();
        return;
    }
    play_item = -1;
    mode = NORMAL;
    mode_setup_normal();
}

// KEY2 lang beim Abspielen: zurueck in die Auswahl, falls es eine gibt
static void anim_back(void)
{
    if (store_count() > 1)
        enter_anim_list();
    else
        return_to_menu();
}

void return_to_menu()
{
    // BT-PAIRING verlassen: nicht mehr erreichbar, eine offene Verbindung
    // (z. B. Handy-App) wird getrennt
    if (mode == DOWNLOAD && !badge_cfg.ble_always_on)
        ble_disable_advertise();
    stop_all_animation();
    progress_end();
    tmos_stop_task(common_taskid, STOPWATCH_TICK);
    sw_state = SW_STOPPED;

    mode = MENU;
    btn_onOnePress(KEY_UP, menu_up);
    btn_onOnePress(KEY_DOWN, menu_down);
#if HW_KEY_COUNT == 4
    btn_onLongPress(KEY1, NULL);
    btn_onLongPress(KEY2, NULL);
    auxbtn_onOnePress(KEY3, menu_select);
    auxbtn_onOnePress(KEY4, return_to_menu);
#else
    btn_onLongPress(KEY1, menu_select);
    btn_onLongPress(KEY2, NULL);
#endif
    disp_menu();
}

static int charging_wait_key(int ms)
{
	// Ladebildschirm per Tastendruck verlassen (upstream bleibt er bis Akku voll)
	for (int t = 0; t < ms; t += 10) {
		if (isPressed(KEY1) || isPressed(KEY2)) {
			while (isPressed(KEY1) || isPressed(KEY2))
				DelayMs(10);
			return 1;
		}
		DelayMs(10);
	}
	return 0;
}

#define CHARGE_SPRITE_COL 16  // eigenes Ladebild: Spalten 16-43, links der Akku

// Eigenes Bild aus dem Speicher, sonst das eingebaute (tools/make_default_sprites.py)
static int open_sprite(anim_t *a, int target, const uint8_t *def, uint32_t def_len)
{
	const uint8_t *data;
	uint32_t len;
	if (!store_sprite(target, &data, &len) && !anim_open(a, data, len))
		return 0;
	return anim_open(a, def, def_len);
}

static void disp_charging()
{
	static anim_t a; // Ladebild, FOSSASIA-Logo nur noch, wenn es nicht lesbar ist
	int own = !open_sprite(&a, STORE_CHARGE, default_charge_anim, sizeof(default_charge_anim));
	uint32_t ms = 0, next_bat = 0, next_frame_us = 0;
	int blink = 0;

	while (1) {
		if (ms >= next_bat) {
			btn_tick();
			int percent = batt_raw2percent(batt_raw());

			if (!charging_status()) {
				disp_bat_stt(percent, 7, 2);
				DelayMs(500);
				return;
			}
			disp_bat_stt(blink ? percent : 0, 2, 2);
			if (!own && ani_xbm_next_frame(&fabm_xbm, fb, 16, 0) == 0) {
				fb_puts(VERSION_ABBR, sizeof(VERSION_ABBR), 16, 2);
				fb_putchar(' ', 40, 2);
			}
			blink = !blink;
			next_bat += 500;
		}
		if (own && ms * 1000 >= next_frame_us) {
			uint16_t fr[LED_COLS];
			if (anim_next(&a, fr))
				own = 0; // kaputt: ab jetzt Standard
			else
				for (int x = CHARGE_SPRITE_COL; x < LED_COLS; x++)
					fb[x] = fr[x];
			next_frame_us += a.frame_us ? a.frame_us : 1000;
		}
		if (charging_wait_key(10))
			return;
		ms += 10;
	}
}

/* Startbild (eigenes oder eingebautes) einmal abspielen, Tastendruck bricht ab.
 * Eine beim Aufwecken noch gedrueckte Taste zaehlt erst nach dem Loslassen.
 * 0 = nicht lesbar, dann laeuft das alte Startbild aus der Config */
static int play_boot_sprite()
{
	static anim_t a;
	if (open_sprite(&a, STORE_BOOT, default_boot_anim, sizeof(default_boot_anim)))
		return 0;

	int armed = 0;
	uint32_t us = 0, next_us = 0;
	for (uint32_t f = 0; f < a.frames; f++) {
		if (anim_next(&a, (uint16_t *)fb))
			break;
		next_us += a.frame_us;
		for (; us < next_us; us += 1000) {
			int down = isPressed(KEY1) || isPressed(KEY2);
			if (down && armed) {
				while (isPressed(KEY1) || isPressed(KEY2))
					DelayMs(10);
				goto done;
			}
			if (!down)
				armed = 1;
			DelayMs(1);
		}
	}
done:
	memset((void *)fb, 0, sizeof(fb));
	return 1;
}

static void mode_setup_normal()
{
	btn_onOnePress(KEY1, player_pause);
	btn_onOnePress(KEY2, player_next);
	btn_onLongPress(KEY1, NULL);
	btn_onLongPress(KEY2, anim_back);
#if HW_KEY_COUNT == 4
	auxbtn_onOnePress(KEY3, NULL);
	auxbtn_onOnePress(KEY4, anim_back);
#endif
	start_normal_animation();
}

static void disp_ble_off()
{
    memset(fb, 0, sizeof(fb));
    fb_puts_small("SAVED", 5, 4, 0);
    fb_puts_small("BT OFF", 6, 4, 6);
}

/* Fortschritt beim Empfang (neuer Dienst oder alter Weg) und beim Umwandeln
 * der alten Daten. Bleibt stehen, bis alles gespeichert ist. */
enum { PROG_NONE = 0, PROG_UPLOAD, PROG_LEGACY };
static int progress_src;
static uint32_t legacy_done, legacy_total;

static void disp_progress(const char *label, uint32_t done, uint32_t total)
{
	char buf[12];
	int n = 0;
	int pct = total ? (int)((uint64_t)done * 100 / total) : 0;
	while (*label)
		buf[n++] = *label++;
	buf[n++] = ' ';
	if (pct >= 100) buf[n++] = '1';
	if (pct >= 10) buf[n++] = '0' + (pct / 10) % 10;
	buf[n++] = '0' + pct % 10;
	buf[n++] = '%';
	buf[n] = 0;
	memset(fb, 0, sizeof(fb));
	fb_puts_small(buf, n, 0, 0);
	int w = total ? (int)((uint64_t)done * LED_COLS / total) : 0;
	for (int i = 0; i < w; i++)
		fb[i] |= 0x3 << 8;
}

static void disp_upload()
{
	store_status_t st;
	store_up_status(&st);
	if (st.busy) {
		disp_progress("SAVE", store_conv_progress(), 100);
	} else if (progress_src == PROG_LEGACY) {
		disp_progress("RX", legacy_done, legacy_total);
	} else if (st.state == UP_VERIFY) {
		disp_progress("CHECK", 1, 1);
	} else {
		disp_progress("RX", st.received, st.total);
	}
}

static void progress_begin(int src)
{
	if (progress_src == PROG_NONE) {
		stop_all_animation();
		tmos_stop_task(common_taskid, STOPWATCH_TICK);
		tmos_stop_task(common_taskid, BLE_OFF_DONE);
		sw_state = SW_STOPPED;
		btn_onOnePress(KEY1, NULL);
		btn_onOnePress(KEY2, NULL);
		btn_onLongPress(KEY1, NULL);
		btn_onLongPress(KEY2, return_to_menu);
		tmos_start_reload_task(common_taskid, UPLOAD_TICK,
					UPLOAD_TICK_T / 625);
	}
	progress_src = src;
	disp_upload();
}

static void progress_end()
{
	tmos_stop_task(common_taskid, UPLOAD_TICK);
	progress_src = PROG_NONE;
}

void legacy_rx_progress(uint32_t done, uint32_t total)
{
	legacy_done = done;
	legacy_total = total;
	if (progress_src != PROG_LEGACY)
		progress_begin(PROG_LEGACY);
}

void legacy_rx_finished()
{
	if (progress_src == PROG_NONE)
		progress_begin(PROG_LEGACY);
	legacy_done = legacy_total;
	disp_upload(); // zeigt "SAVE", bis STORE_EV_CONV_DONE kommt
}

static void disp_upload_error(int err)
{
	char buf[2] = { '0' + err % 10, 0 };
	memset(fb, 0, sizeof(fb));
	fb_puts_small("UPLOAD", 6, 0, 0);
	fb_puts_small("ERROR", 5, 0, 6);
	fb_puts_small(buf, 1, 24, 6);
}

void store_event(int ev)
{
	if (common_taskid == INVALID_TASK_ID)
		return; // beim Start (store_init), noch keine Anzeige
	switch (ev) {
	case STORE_EV_UP_BEGIN:
		progress_begin(PROG_UPLOAD);
		break;
	case STORE_EV_UP_DONE:
		progress_end();
		handle_after_rx();
		break;
	case STORE_EV_CONV_DONE:
		// nur nach einem Empfang, nicht wenn inzwischen jemand im Menue ist
		if (progress_src == PROG_LEGACY) {
			progress_end();
			handle_after_rx();
		}
		break;
	case STORE_EV_UP_ERROR: {
		store_status_t st;
		store_up_status(&st);
		progress_end();
		disp_upload_error(st.err);
		break;
	}
	default:
		break;
	}
}

void handle_after_rx()
{
    if (badge_cfg.reset_rx) {
        SYS_ResetExecute();
    } else {
        tmos_stop_task(common_taskid, STOPWATCH_TICK);
        sw_state = SW_STOPPED;
        stop_all_animation();
        disp_ble_off();
        tmos_start_task(common_taskid, BLE_OFF_DONE, 1500000 / 625);  
    }
}

#ifdef PINSCAN
/* Diagnose: zeigt den freien Pin an, der sich gegenueber dem Ruhezustand
 * aendert (U = mit Pull-up gelesen, D = mit Pull-down gelesen).
 * KEY2 (PB22) 3 s halten springt in den Bootloader. */
#define SCAN_PA (0xFFFF & ~(GPIO_Pin_4 | GPIO_Pin_10 | GPIO_Pin_11 | \
				GPIO_Pin_12 | GPIO_Pin_15))
#define SCAN_PB (GPIO_Pin_16 | GPIO_Pin_17 | GPIO_Pin_22)

static void scan_read(GPIOModeTypeDef mode, uint32_t *a, uint32_t *b)
{
	PFIC_DisableIRQ(TMR0_IRQn);
	GPIOA_ModeCfg(SCAN_PA, mode);
	GPIOB_ModeCfg(SCAN_PB, mode);
	PFIC_EnableIRQ(TMR0_IRQn);
	mDelaymS(3);
	*a = GPIOA_ReadPort() & SCAN_PA;
	*b = GPIOB_ReadPort() & SCAN_PB;
}

static void pinscan(void)
{
	uint32_t a0u, b0u, a0d, b0d, au, bu, ad, bd;
	int hold = 0;
	char s[8] = { 0 };

	memset(fb, 0, sizeof(fb));
	fb_puts("SCAN", 4, 0, 2);
	mDelaymS(500);
	scan_read(GPIO_ModeIN_PU, &a0u, &b0u);
	scan_read(GPIO_ModeIN_PD, &a0d, &b0d);
	memset(fb, 0, sizeof(fb));
	fb_puts("----", 4, 0, 2);

	while (1) {
		scan_read(GPIO_ModeIN_PU, &au, &bu);
		scan_read(GPIO_ModeIN_PD, &ad, &bd);

		hold = ((bu & GPIO_Pin_22) == 0) ? hold + 1 : 0;
		if (hold > 500) // ca. 3 s
			reset_jump();

		/* PA1 (KEY1) gesondert: Pegel mit Pull-up/Pull-down als H/L. Ohne externen
		 * Widerstand in Ruhe "HL", gedrueckt "LL" (gegen GND) bzw. "HH" (gegen VCC) */
		uint32_t da = ((au ^ a0u) | (ad ^ a0d)) & ~GPIO_Pin_1;
		uint32_t db = (bu ^ b0u) | (bd ^ b0d);
		int found = 0;
		for (int p = 0; p < 40; p++) {
			int isA = p < 16;
			int bit = isA ? p : p - 16;
			if (!(((isA ? da : db) >> bit) & 1))
				continue;
			int u = (((isA ? au ^ a0u : bu ^ b0u) >> bit) & 1);
			int d = (((isA ? ad ^ a0d : bd ^ b0d) >> bit) & 1);
			int n = 0;
			s[n++] = isA ? 'A' : 'B';
			if (bit >= 10) s[n++] = '0' + bit / 10;
			s[n++] = '0' + bit % 10;
			s[n++] = ' ';
			if (u) s[n++] = 'U';
			if (d) s[n++] = 'D';
			s[n] = 0;
			memset(fb, 0, sizeof(fb));
			fb_puts(s, n, 0, 2);
			found = 1;
			break;
		}
		if (!found) {
			char a1[6] = { 'A', '1', ' ', (au & GPIO_Pin_1) ? 'H' : 'L',
					(ad & GPIO_Pin_1) ? 'H' : 'L', 0 };
			if (memcmp(a1, s, sizeof(a1))) {
				memcpy(s, a1, sizeof(a1));
				memset(fb, 0, sizeof(fb));
				fb_puts(s, 5, 0, 2);
			}
		}
	}
}
#endif

/* Absturzanzeige statt stillem Neustart: zeigt mcause/mepc (Seite 1) bzw.
 * mtval/sp (Seite 2, mit KEY1 umschalten). KEY2 lang -> Bootloader. */
static void fault_hex(char *s, char tag, uint32_t v)
{
	s[0] = tag;
	for (int i = 0; i < 8; i++) {
		int d = (v >> (28 - 4 * i)) & 0xF;
		s[1 + i] = d < 10 ? '0' + d : 'A' + d - 10;
	}
	s[9] = 0;
}

__INTERRUPT
__HIGH_CODE
void HardFault_Handler(void)
{
	uint32_t mcause, mepc, mtval, sp;
	char l1[10], l2[10];
	int page = 0, k1 = 0, hold2 = 0;

	asm volatile("csrr %0, mcause" : "=r"(mcause));
	asm volatile("csrr %0, mepc" : "=r"(mepc));
	asm volatile("csrr %0, mtval" : "=r"(mtval));
	asm volatile("mv %0, sp" : "=r"(sp));

	while (1) {
		memset((void *)fb, 0, sizeof(fb));
		if (page == 0) {
			fault_hex(l1, 'C', mcause);
			fault_hex(l2, 'P', mepc);
		} else {
			fault_hex(l1, 'T', mtval);
			fault_hex(l2, 'S', sp);
		}
		fb_puts_small(l1, 9, 0, 0);
		fb_puts_small(l2, 9, 0, 6);

		for (int d = 0; d < LED_COLS / 2; d++) {
			led_write2dcol(d, fb[2 * d], fb[2 * d + 1]);
			mDelayuS(300);
			leds_releaseall();
			mDelayuS(100);
		}

		int p1 = isPressed(KEY1);
		if (p1 && !k1)
			page = !page;
		k1 = p1;
		hold2 = isPressed(KEY2) ? hold2 + 1 : 0;
		if (hold2 > 200)
			reset_jump(); // KEY2 gehalten -> Bootloader
	}
}

int main()
{
	SetSysClock(CLK_SOURCE_PLL_60MHz);
	
	debug_init();
	PRINT("\nDebug console is on UART%d\n", DEBUG);

	cdc_onWrite(legacy_usb_rx);
	hiddev_onWrite(legacy_usb_rx);
	usb_start();

	led_init();
	TMR0_TimerInit((FREQ_SYS / 2000) / 6); // 12 kHz -> ca. 136 Hz Bildrate (upstream: /2 = 45 Hz, flimmert)
	TMR0_ITCfg(ENABLE, TMR0_3_IT_CYC_END);
	PFIC_EnableIRQ(TMR0_IRQn);

#ifdef PINSCAN
	pinscan();
#endif

	btn_init();
	btn_onLongPress(KEY1, menu_select);

#if HW_KEY_COUNT == 4
	auxbtn_init();
	auxbtn_onOnePress(KEY3, menu_select);
	auxbtn_onOnePress(KEY4, return_to_menu);
#endif

	power_init();
	disp_charging();
	cfg_init();
	key1_set_active_high(badge_cfg.key1_high);
	btn_onOnePress(KEY_UP, menu_up); // Richtung steht erst jetzt fest
	btn_onOnePress(KEY_DOWN, menu_down);
	xbm_t spl = {
		.bits = &(badge_cfg.splash_bm_bits),
		.w = badge_cfg.splash_bm_w,
		.h = badge_cfg.splash_bm_h,
		.fh = badge_cfg.splash_bm_fh,
	};
	if (!play_boot_sprite())
		play_splash(&spl, 0, 0, badge_cfg.splash_speedT);

	store_init(); // alte Texte/Bitmaps ggf. ins neue Format umwandeln

	ble_setup();

	spawn_tasks();
	store_task_init();
	player_init();
	btn_init_task();
#if HW_KEY_COUNT == 4
	auxbtn_init_task();
#endif
	game_init();
	flappy_init();
	pong_init();
	life_init();
#ifdef FLASHTEST
	flashtest_init();
#endif
	stop_all_animation();

	btn_clear_pending();
	mode = MENU;
	disp_menu();
	while (1) {
		TMOS_SystemProcess();
	}
}

__INTERRUPT
__HIGH_CODE
void TMR0_IRQHandler(void)
{
	static int i;
	static led_dcol_t next;
	int state;

	if (TMR0_GetITFlag(TMR0_3_IT_CYC_END)) {
		TMR0_ClearITFlag(TMR0_3_IT_CYC_END);
		i++;
		state = i&3;

		uint8_t b = badge_cfg.led_brightness;
		if (state == 0) {
			if ((i >> 1) >= LED_COLS)
				i = 0;
			led_show(&next); // vorberechnet, nur Register schreiben
			if (b >= 4) {
				// dunkler als 25 %: schon im Leucht-Tick (ca. 83 us)
				// wieder abschalten, Bildrate bleibt gleich
				mDelayuS(b == 4 ? 40 : 15);
				leds_off();
			}
			return;
		}
		if (b >= 4 || state > (b & 3))
			leds_off();
		if (state == 3) { // naechste Doppelspalte vorberechnen
			int d = (i >> 2) + 1;
			if (d >= LED_COLS / 2)
				d = 0;
			led_prepare2dcol(&next, d, fb[2 * d], fb[2 * d + 1]);
		}
	}
}