/* Geaendert fuer led-badge, Liste der Aenderungen: docs/firmware.md */
#include <CH58x_common.h>

#include "power.h"
#include "button.h"
#include "config.h"
#include "debug.h"
#include "leddrv.h"

/* Reset in den ROM-Bootloader, der dabei KEY2 (PB22) prueft. Dieselbe
 * Sequenz wie der SDK-HardFault_Handler (CH58x_sys.c): Erst
 * R16_INT32K_TUNE = 0xFFFF, dann der Software-Reset. Ohne diesen Schritt
 * startet nach dem Software- oder Watchdog-Reset direkt wieder die Firmware.
 * Upstream springt nach 0x00, das Startup-Code wirft im User-Modus eine
 * Exception und landet so im SDK-Handler. Die eigene Absturzanzeige
 * (main.c) ersetzt diesen, deshalb hier direkt */
void reset_jump(void)
{
	// alle Interrupts aus (auch der LED-Scan), damit das Fenster nach
	// sys_safe_access_enable() nicht von einem Interrupt verpasst wird
	PFIC->IRER[0] = 0xFFFFFFFF;
	PFIC->IRER[1] = 0xFFFFFFFF;
	leds_releaseall();

	FLASH_ROM_SW_RESET();
	sys_safe_access_enable();
	R16_INT32K_TUNE = 0xFFFF;
	sys_safe_access_enable();
	R8_RST_WDOG_CTRL |= RB_SOFTWARE_RESET;
	sys_safe_access_disable();
	while (1);
}

/* Eine Flanke zwischen dem Freigeben des Interrupts und dem Shutdown (z. B.
 * Ladestecker) landete im Standard-Handler des SDK, einer Endlosschleife:
 * Badge dunkel, keine Taste, kein Wecken mehr */
__INTERRUPT
__HIGH_CODE
void GPIOA_IRQHandler(void)
{
	GPIOA_ClearITFlagBit(0xFFFF);
}

void poweroff()
{
	// Tastenabfrage aus: sie schaltet den Pull an KEY1 um, das waere eine Weckflanke
	PFIC_DisableIRQ(TMR3_IRQn);

	// zuletzt erkannte KEY1-Richtung merken, falls OFF ohne KEY1 kommt (BLE)
	if (badge_cfg.key1_high != key1_active_high()) {
		badge_cfg.key1_high = key1_active_high();
		cfg_writeflash_def(&badge_cfg);
	}

	// Stop wasting energy
	GPIOA_ModeCfg(GPIO_Pin_All, GPIO_ModeIN_Floating);
	GPIOB_ModeCfg(GPIO_Pin_All, GPIO_ModeIN_Floating);

	// Configure wake-up
	key1_wake_cfg();
	GPIOA_ModeCfg(CHARGE_STT_PIN, GPIO_ModeIN_PU);
	GPIOA_ITModeCfg(CHARGE_STT_PIN, GPIO_ITMode_FallEdge);
	DelayMs(5);
	GPIOA_ClearITFlagBit(0xFFFF); // vorgemerkte Flanken verwerfen
	PFIC_EnableIRQ(GPIO_A_IRQn);
	PWR_PeriphWakeUpCfg(ENABLE, RB_SLP_GPIO_WAKE, Long_Delay);

	/* Good bye */
	LowPower_Shutdown(0);
}

void power_init()
{
	GPIOA_ModeCfg(CHARGE_STT_PIN, GPIO_ModeIN_PU);
	Calibration_LSI(Level_128);
	GPIOA_ModeCfg(GPIO_Pin_5, GPIO_ModeIN_Floating);
	ADC_ExtSingleChSampInit(SampleFreq_3_2, ADC_PGA_0);

	int16_t adc_calib = ADC_DataCalib_Rough();
	PRINT("RoughCalib_Value = %d \n", adc_calib);

	ADC_ChannelCfg(1);
}

int batt_raw()
{
	int ret = 0;

	PRINT("ADC reading: \n");
	uint16_t buf[20];
	for(int i = 0; i < 20; i++) {
		uint16_t adc = ADC_ExcutSingleConver();
		ret += adc;
		PRINT("%d \n", adc);
	}

	return ret / 20;
}

int charging_status()
{
	// PA0 wird in power_init() einmalig konfiguriert. GPIOA_ModeCfg() hier
	// (Read-Modify-Write) kollidierte mit dem LED-Interrupt -> Display-Glitches
	return GPIOA_ReadPortPin(CHARGE_STT_PIN) == 0;
}

/* Akku 3,3 V = 0 %, 4,2 V = 100 %. ADC 12 bit bis 2,1 V hinter einem
 * Teiler 182k/100k, also U = raw * 2100 mV / 4096 * 282 / 100
 * = raw * 5922 / 4096 mV. Ganzzahlig gerechnet, die Gleitkomma-Version
 * (upstream) zog ca. 6,5 KB Softfloat-Routinen in die Firmware und ergab
 * fuer alle raw-Werte dasselbe */
#define BATT_MV_NUM   5922   // mV je raw, mal 4096
#define BATT_0_PCT    (3300 * 4096)
#define BATT_RANGE    (900 * 4096)

int batt_raw2percent(int r)
{
	int d = r * BATT_MV_NUM - BATT_0_PCT;
	if (d < BATT_RANGE) {
		// Negative values meaning the battery is not connected or died
		return d / (BATT_RANGE / 100);
	}
	return 100;
}

int batt_raw2mv(int r)
{
	return r * BATT_MV_NUM / 4096;
}

/* Temperatur des Chips in Grad C. Der ADC misst sonst nur den Akku, deshalb
 * danach die Einstellung von power_init() zurueckholen. Die ersten Werte nach
 * dem Umschalten verwerfen (Fuehler schwingt ein) */
int chip_temperature()
{
	uint8_t tkey = R8_TKEY_CFG;
	uint8_t sensor = R8_TEM_SENSOR;
	uint8_t channel = R8_ADC_CHANNEL;
	uint8_t cfg = R8_ADC_CFG;
	int sum = 0;

	ADC_InterTSSampInit();
	DelayUs(100);
	for (int i = 0; i < 4; i++)
		ADC_ExcutSingleConver();
	for (int i = 0; i < 16; i++)
		sum += ADC_ExcutSingleConver();

	R8_TEM_SENSOR = sensor;
	R8_ADC_CHANNEL = channel;
	R8_ADC_CFG = cfg;
	R8_TKEY_CFG = tkey;

	return adc_to_temperature_celsius(sum / 16);
}
