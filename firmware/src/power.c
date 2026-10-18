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

#define ZERO_PERCENT_THRES      (3.3)
#define _100_PERCENT_THRES      (4.2)
#define ADC_MAX_VAL             (4096.0) // 12 bit
#define ADC_MAX_VOLT            (2.1)   // Volt
#define R1                      (182.0) // kOhm
#define R2                      (100.0) // kOhm
#define PERCENT_RANGE           (_100_PERCENT_THRES - ZERO_PERCENT_THRES)
#define VOLT_DIV(v)             ((v) / (R1 + R2) * R2) // Voltage divider
#define VOLT_DIV_INV(v)         ((v) / R2 * (R1 + R2)) // .. Inverse
#define ADC2VOLT(raw)           ((raw) / ADC_MAX_VAL * ADC_MAX_VOLT)
#define VOLT2ADC(volt)          ((volt) / ADC_MAX_VOLT * ADC_MAX_VAL)

int batt_raw2percent(int r)
{
	float vadc = ADC2VOLT(r);
	float vbat = VOLT_DIV_INV(vadc);
	float strip = vbat - ZERO_PERCENT_THRES;
	if (strip < PERCENT_RANGE) {
		// Negative values meaning the battery is not connected or died
		return (int)(strip / PERCENT_RANGE * 100.0);
	}
	return 100;
}
