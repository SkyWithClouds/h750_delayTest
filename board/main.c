#include "board.h"
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <sys/types.h>

Meter meter;
static Storage samples __attribute__((section(".samples"), aligned(32)));
extern unsigned char _end[], _stack_bottom[], _estack[];
static unsigned char *heap;
static unsigned min_stack;
void _init(void) {
}
void _fini(void) {
}
void *_sbrk(ptrdiff_t increment) {
    if (!heap)
        heap = _end;
    if (increment < 0 || (size_t)increment > (size_t)(_stack_bottom - heap)) {
        errno = ENOMEM;
        return (void *)-1;
    }
    unsigned char *old = heap;
    heap += increment;
    return old;
}

static void stack_paint(void) {
    uint32_t key = lock_irq();
    uintptr_t top = __get_MSP() - 256;
    for (uint8_t *p = _stack_bottom; (uintptr_t)p < top; p++)
        *p = 0xa5;
    unlock_irq(key);
}
static void stack_check(void) {
    unsigned char *p = _stack_bottom;
    while (p < _estack && *p == 0xa5)
        p++;
    min_stack = (unsigned)(p - _stack_bottom);
    if (min_stack < 512)
        trip(CLOCK_FAULT);
}

static char tx[LINE], rx[40];
static size_t pos, length, used;
static bool discard, dumping, announce = true;
static uint32_t line, dump_id;
static void raw_report(void) {
    const Event *e = &meter.last;
    pos = 0;
    length = snprintf(tx, LINE, "FRAME%u SEQ%lu T%lu GAP_TICK%lu LEN%u ", e->frame,
                      (unsigned long)e->serial, (unsigned long)e->tick,
                      (unsigned long)poller.interval_ticks, e->size);
    for (unsigned i = 0; i < e->size && length + 5 < LINE; i++)
        length += snprintf(tx + length, LINE - length, "%02X", e->data[i]);
    tx[length++] = '\r';
    tx[length++] = '\n';
}
static void handle_command(void) {
    rx[used] = 0;
    used = 0;
    if (!strcmp(rx, "STOP"))
        dumping = false;
    if (dumping)
        return;
    if (!strcmp(rx, "RAW") && !running(&meter) && pos == length) {
        raw_report();
        return;
    }
    bool ok = command(&meter, rx);
    if (ok && !strcmp(rx, "DUMP CSV")) {
        dumping = true;
        dump_id = meter.run.id;
        line = 0;
    } else if (ok)
        announce = true;
    else if (pos == length) {
        length = snprintf(tx, sizeof tx, "REJECTED\r\n");
        pos = 0;
    }
}
void console_service(void) {
    uint32_t flags = USART1->ISR;
    if (flags & (USART_ISR_ORE | USART_ISR_FE | USART_ISR_NE)) {
        USART1->ICR = USART_ICR_ORECF | USART_ICR_FECF | USART_ICR_NECF;
        used = 0;
        discard = true;
        if (running(&meter))
            trip(BAD_STREAM);
    }
    if (flags & USART_ISR_RXNE_RXFNE) {
        unsigned c = USART1->RDR & 255;
        if (c == '\r' || c == '\n') {
            if (used && !discard)
                handle_command();
            used = 0;
            discard = false;
        } else if (!discard && c >= 32 && c < 127 && used < sizeof rx - 1)
            rx[used++] = (char)c;
        else
            discard = true;
    }
    if (pos == length) {
        pos = length = 0;
        if (dumping) {
            if (running(&meter) || meter.run.id != dump_id)
                dumping = false;
            else {
                length = csv_line(&meter, line++, tx);
                if (!length)
                    dumping = false;
            }
        } else if (announce) {
            announce = false;
            length = status_line(&meter, &poller, tx);
            if (length > 2 && length + 36 < LINE) {
                length -= 2;
                length += snprintf(tx + length, LINE - length, " STAGE%u STACK_FREE%u\r\n",
                                   enum_stage, min_stack);
            }
        }
    }
    if (pos < length && (USART1->ISR & USART_ISR_TXE_TXFNF))
        USART1->TDR = (uint8_t)tx[pos++];
}

static void service(void) {
    static State previous;
    static uint8_t prev_stage;
    static uint32_t last_run, base_missed, base_irq;
    Event event;
    drain_timing();
    uint32_t key = lock_irq();
    Stop reason = emergency;
    emergency = NONE;
    unlock_irq(key);
    if (reason != NONE) {
        if (reason == USB_FAULT && running(&meter))
            meter.run.errors++;
        meter_stop(&meter, reason);
    }
    while (ring_get(&queue, &event)) {
        drain_timing();
        meter_event(&meter, &event);
        if (emergency)
            break;
    }
    if (emergency)
        return;
    key = lock_irq();
    uint32_t now = TIM2->CNT, sof = sof_tick;
    bool valid = sof_seen && streaming;
    bool drained = ring_empty(&queue);
    unlock_irq(key);
    meter_sof_step(&meter, now, sof, valid, drained);
    if (meter.run.id != last_run) {
        last_run = meter.run.id;
        base_missed = poller.missed;
        base_irq = poller.duplicate_irq;
    }
    if (meter.live_run && !running(&meter)) {
        meter.live_run = false;
        meter.run.missed = poller.missed - base_missed;
        meter.run.irq_duplicates = poller.duplicate_irq - base_irq;
        meter.run.peak = queue.peak;
        summarize(&meter);
        stack_check();
        announce = true;
    }
    if (enum_stage != prev_stage || (meter.state != previous && !running(&meter)))
        announce = true;
    meter.stage = enum_stage;
    previous = meter.state;
    prev_stage = enum_stage;
}
static bool offline_checks(void) {
    // Tests the internal time base and data path only. Never read a pad as electrical approval.
    uint32_t before = TIM2->CNT;
    Event a = {.serial = 1, .tick = before}, b;
    if (!ring_put(&queue, &a) || !ring_get(&queue, &b) || b.tick != before || !ring_empty(&queue))
        return false;
    for (unsigned i = 0; i < 10000; i++) {
        if (TIM2->CNT != before)
            return !(GPIOB->ODR & GPIO_PIN_13) && !(TIM5->CR1 & TIM_CR1_CEN);
    }
    return false;
}
int main(void) {
    if (!board_init()) {
        for (;;)
            __WFI();
    }
    stack_paint();
    stack_check();
    ring_init(&queue);
    meter_init(&meter, &samples, (Port){NULL, schedule_switch, force_off}, drive_permitted(),
               PA0_VERIFIED, TIM2->CNT);
    screen_init();
    if (!offline_checks())
        meter_stop(&meter, CLOCK_FAULT);
    else if (host_permitted() && !host_init())
        meter_stop(&meter, ENUM_FAILED);
    for (;;) {
        service();
        console_service();
        host_service();
        screen_service();
        watchdog_feed();
    }
}
