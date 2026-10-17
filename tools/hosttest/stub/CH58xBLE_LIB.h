#ifndef HOST_BLE_LIB_H
#define HOST_BLE_LIB_H
#include <stdint.h>
typedef uint8_t tmosTaskID;
typedef uint16_t (*tmosTaskFn)(tmosTaskID, uint16_t);
#define INVALID_TASK_ID 0xFF
#define SYS_EVENT_MSG 0x8000
tmosTaskID TMOS_ProcessEventRegister(tmosTaskFn fn);
uint8_t tmos_set_event(tmosTaskID id, uint16_t ev);
uint8_t *tmos_msg_receive(tmosTaskID id);
uint8_t tmos_msg_deallocate(uint8_t *msg);
uint32_t TMOS_GetSystemClock(void);
uint8_t tmos_start_task(tmosTaskID id, uint16_t ev, uint32_t t);
#endif
