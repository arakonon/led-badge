/* Geaendert fuer led-badge, Liste der Aenderungen: docs/firmware.md */
#include "CH58xBLE_LIB.h"
#include "button.h"
#include <stdbool.h>

#define DEBOUNCE_HIGH_THRES (200) // 0-255
#define DEBOUNCE_LOW_THRES  (55)  // 0-255
#define LONGPRESS_THRES     (25)  // Hz
#define BUTTON_SCAN_FREQ    (50)  // Hz

static volatile void (*onePressHandler[KEY_INDEX])(void) = { NULL };
static volatile void (*longPressHandler[KEY_INDEX])(void) = { NULL };

static volatile bool onePressPending[KEY_INDEX] = { false };
static volatile bool longPressPending[KEY_INDEX] = { false };

static tmosTaskID button_task_id = INVALID_TASK_ID;
#define BTN_PRESS (1 << 0)
static uint16_t btn_task(tmosTaskID, uint16_t);

/* KEY1 (PA1) hat auf keiner der Platinen einen externen Widerstand. Losgelassen
 * folgt der Pin dem internen Pull (Pull-up H, Pull-down L), gedrueckt zwingt
 * der Taster ihn auf GND bzw. VCC und beide Messungen sind gleich. Daraus folgt
 * auch die Richtung, sie bestimmt den Ruhe-Pull und die Weckflanke */
static volatile uint8_t key1_high; // 1 = KEY1 schaltet gegen VCC
#define KEY1_SETTLE_US (5) // interner Pull, nur Pin- und Leiterbahnkapazitaet

__HIGH_CODE
static void key1_pull(int up)
{
	// TMR0 (LED-Scan) aendert dieselben Port-Register per Read-Modify-Write
	uint32_t t0 = PFIC_GetStatusIRQ(TMR0_IRQn);
	PFIC_DisableIRQ(TMR0_IRQn);
	if (up) {
		R32_PA_PD_DRV &= ~KEY1_PIN;
		R32_PA_PU |= KEY1_PIN;
	} else {
		R32_PA_PU &= ~KEY1_PIN;
		R32_PA_PD_DRV |= KEY1_PIN;
	}
	if (t0)
		PFIC_EnableIRQ(TMR0_IRQn);
}

__HIGH_CODE
int key1_down(void)
{
	// keine Tastenabfrage (TMR3) mitten in einer Messung aus dem Hauptkontext
	uint32_t t3 = PFIC_GetStatusIRQ(TMR3_IRQn);
	PFIC_DisableIRQ(TMR3_IRQn);
	key1_pull(1);
	mDelayuS(KEY1_SETTLE_US);
	int up = GPIOA_ReadPortPin(KEY1_PIN) != 0;
	key1_pull(0);
	mDelayuS(KEY1_SETTLE_US);
	int down = GPIOA_ReadPortPin(KEY1_PIN) != 0;
	if (up == down)
		key1_high = up;
	key1_pull(!key1_high);
	if (t3)
		PFIC_EnableIRQ(TMR3_IRQn);
	return up == down;
}

int key1_active_high(void)
{
	return key1_high;
}

void key1_set_active_high(int high)
{
	key1_high = !!high;
	key1_pull(!key1_high);
}

void key1_wake_cfg(void)
{
	GPIOA_ModeCfg(KEY1_PIN, key1_high ? GPIO_ModeIN_PD : GPIO_ModeIN_PU);
	GPIOA_ITModeCfg(KEY1_PIN, key1_high ? GPIO_ITMode_RiseEdge
					    : GPIO_ITMode_FallEdge);
}

void btn_init()
{
	GPIOA_ModeCfg(KEY1_PIN, key1_high ? GPIO_ModeIN_PD : GPIO_ModeIN_PU);
	GPIOB_ModeCfg(KEY2_PIN, GPIO_ModeIN_PU);

	TMR3_TimerInit(FREQ_SYS/BUTTON_SCAN_FREQ);
	TMR3_ITCfg(ENABLE, TMR0_3_IT_CYC_END);
	PFIC_EnableIRQ(TMR3_IRQn);
}

void btn_init_task(void)
{
	button_task_id = TMOS_ProcessEventRegister(btn_task);
}

void btn_onOnePress(int key, void (*handler)(void))
{
	if (key >= KEY_INDEX) return;
	onePressHandler[key] = handler;
}

/* Waehrend des Starts aufgelaufene Tastendruecke verwerfen (z. B. das
 * Loslassen von KEY1 nach dem Aufwecken), sonst wirken sie im Menue nach */
void btn_clear_pending(void)
{
	for (int i = 0; i < KEY_INDEX; i++) {
		onePressPending[i] = false;
		longPressPending[i] = false;
	}
}

void btn_onLongPress(int key, void (*handler)(void))
{
	if (key >= KEY_INDEX) return;
	longPressHandler[key] = handler;
}

void btn_tick(void)
{
	for (int i = 0; i < KEY_INDEX; i++) {
		if (onePressPending[i]) {
			onePressPending[i] = false;
			if (onePressHandler[i]) onePressHandler[i]();
		}
		if (longPressPending[i]) {
			longPressPending[i] = false;
			if (longPressHandler[i]) longPressHandler[i]();
		}
	}
}

static uint16_t btn_task(tmosTaskID id, uint16_t events)
{

	if(events & SYS_EVENT_MSG) {
		uint8 *pMsg = tmos_msg_receive(button_task_id);
		if(pMsg != NULL)
		{
			tmos_msg_deallocate(pMsg);
		}
		return (events ^ SYS_EVENT_MSG);
	}

	if (events & BTN_PRESS) {
		btn_tick();
		return (events ^ BTN_PRESS);
	}

	return events;
}


__HIGH_CODE
static int debounce(int key, int is_press)
{
	static int y[KEY_INDEX], flag[KEY_INDEX];
	if (key >= KEY_INDEX) return 0;
	
	// RC filter
	y[key] -=  y[key] >> 2;
	y[key] += is_press ? 0x3F : 0;

	// Schmitt trigger
	if ((y[key] > DEBOUNCE_HIGH_THRES) && (flag[key] == 0))
		flag[key] = 1;
	if ((y[key] < DEBOUNCE_LOW_THRES) && (flag[key] == 1))
		flag[key] = 0;

	return flag[key];
}

__HIGH_CODE
static void check(int k)
{
	static int hold[KEY_INDEX], is_longpress[KEY_INDEX];
	if (k >= KEY_INDEX) return; // TODO: assert instead

	if (debounce(k, isPressed(k))) {
		hold[k]++;
		if (hold[k] >= LONGPRESS_THRES && is_longpress[k] == 0) {
			is_longpress[k] = 1;
			longPressPending[k] = true;
			if (button_task_id != INVALID_TASK_ID) {
				tmos_set_event(button_task_id, BTN_PRESS);
			}
		}
	} else {
		if (hold[k] > 0 && hold[k] < LONGPRESS_THRES) {
			onePressPending[k] = true;
			if (button_task_id != INVALID_TASK_ID) {
				tmos_set_event(button_task_id, BTN_PRESS);
			}
		}
		is_longpress[k] = 0;
		hold[k] = 0;
	}
}

__HIGH_CODE
static void check_keys()
{
	for (int k=0; k<KEY_INDEX; k++) {
		check(k);
	}
}

__INTERRUPT
__HIGH_CODE
void TMR3_IRQHandler(void)
{
	if (TMR3_GetITFlag(TMR0_3_IT_CYC_END)) {		
		check_keys();
		TMR3_ClearITFlag(TMR0_3_IT_CYC_END);
	}
}
