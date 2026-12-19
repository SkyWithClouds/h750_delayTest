#pragma once
#include "stm32h7xx_hal.h"
#include "output.h"
extern Meter meter;
extern Poll poller;
extern Ring queue;
extern volatile uint32_t sof_tick;
extern volatile bool sof_seen;
extern volatile bool streaming;
extern volatile Stop emergency;
extern volatile uint8_t enum_stage;
bool host_permitted(void);
bool drive_permitted(void);
bool board_init(void);
void watchdog_feed(void);
void force_off(void *ctx);
void trip(Stop reason);
bool schedule_switch(void *ctx, uint32_t at, bool capture);
void drain_timing(void);
bool host_init(void);
void host_service(void);
void screen_init(void);
void screen_service(void);
void console_service(void);
static inline uint32_t lock_irq(void) {
    uint32_t previous = __get_PRIMASK();
    __disable_irq();
    __DMB();
    return previous;
}
static inline void unlock_irq(uint32_t value) {
    __DMB();
    __set_PRIMASK(value);
}
