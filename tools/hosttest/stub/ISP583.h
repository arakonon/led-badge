#ifndef HOST_ISP583_H
#define HOST_ISP583_H
#include <stdint.h>
#define EEPROM_PAGE_SIZE   256
#define EEPROM_BLOCK_SIZE  4096
#define EEPROM_MAX_SIZE    0x8000
#define FLASH_ROM_MAX_SIZE 0x070000
uint32_t FLASH_ROM_ERASE(uint32_t addr, uint32_t len);
uint32_t FLASH_ROM_WRITE(uint32_t addr, void *buf, uint32_t len);
uint32_t EEPROM_READ(uint32_t addr, void *buf, uint32_t len);
uint32_t EEPROM_ERASE(uint32_t addr, uint32_t len);
uint32_t EEPROM_WRITE(uint32_t addr, void *buf, uint32_t len);
extern uint8_t sim_flash[0x40000];
#endif
