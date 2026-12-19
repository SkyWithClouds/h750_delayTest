#include "board.h"

volatile Stop emergency;
static IWDG_HandleTypeDef dog;
static volatile bool closing, edge_mode, deferred;
static volatile unsigned side;
typedef struct {
    uint32_t before, after, sof, contact;
    bool commanded, captured;
} Stamp;
static volatile Stamp stamp[2];

void SysTick_Handler(void) {
    HAL_IncTick();
}
static inline void open_switch(void) {
    GPIOB->BSRR = GPIO_PIN_13 << 16;
    __DSB();
}
void force_off(void *ctx) {
    (void)ctx;
    uint32_t key = lock_irq();
    open_switch();
    closing = deferred = false;
    TIM2->DIER = 0;
    TIM2->CCER = 0;
    TIM2->SR = 0;
    TIM5->CR1 = 0;
    TIM5->SR = 0;
    unlock_irq(key);
}
void trip(Stop why) {
    uint32_t key = lock_irq();
    force_off(NULL);
    if (!emergency || why == UNPLUG)
        emergency = why;
    unlock_irq(key);
}
static void panic(void) {
    __disable_irq();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    open_switch();
    for (;;)
        __WFI();
}
void HardFault_Handler(void) {
    panic();
}
void NMI_Handler(void) {
    panic();
}
void BusFault_Handler(void) {
    panic();
}
void MemManage_Handler(void) {
    panic();
}
void UsageFault_Handler(void) {
    panic();
}
void TIM5_IRQHandler(void) {
    if (TIM5->SR & TIM_SR_UIF)
        trip(GUARD_TRIP);
}

static bool clocks(void) {
    // Only use the high-performance path on a qualified rev V, LDO-supplied board.
    bool host = host_permitted();
    if (host && (HAL_GetREVID() != REV_ID_V || HAL_GetDEVID() != 0x450u))
        return false;
    if (!(PWR->CR3 & PWR_CR3_LDOEN) || (PWR->CR3 & PWR_CR3_BYPASS))
        return false;
    if (HAL_PWREx_ConfigSupply(PWR_LDO_SUPPLY) != HAL_OK)
        return false;
    __HAL_RCC_SYSCFG_CLK_ENABLE();
    if (host) {
        __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE0);
        uint32_t start = HAL_GetTick();
        while (!__HAL_PWR_GET_FLAG(PWR_FLAG_VOSRDY))
            if (HAL_GetTick() - start > 100)
                return false;
    }
    RCC_OscInitTypeDef osc = {0};
    osc.OscillatorType = host ? RCC_OSCILLATORTYPE_HSE : RCC_OSCILLATORTYPE_HSI;
    osc.HSEState = RCC_HSE_ON;
    osc.HSIState = RCC_HSI_ON;
    osc.HSICalibrationValue = RCC_HSICALIBRATION_DEFAULT;
    osc.PLL.PLLState = RCC_PLL_ON;
    osc.PLL.PLLSource = host ? RCC_PLLSOURCE_HSE : RCC_PLLSOURCE_HSI;
    osc.PLL.PLLM = host ? 5 : 8;
    osc.PLL.PLLN = host ? 192 : 40;
    osc.PLL.PLLP = 2;
    osc.PLL.PLLQ = host ? 20 : 4;
    osc.PLL.PLLR = 2;
    osc.PLL.PLLRGE = host ? RCC_PLL1VCIRANGE_2 : RCC_PLL1VCIRANGE_3;
    osc.PLL.PLLVCOSEL = RCC_PLL1VCOWIDE;
    if (HAL_RCC_OscConfig(&osc) != HAL_OK)
        return false;
    RCC_ClkInitTypeDef c = {0};
    c.ClockType = RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_D1PCLK1 |
                  RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2 | RCC_CLOCKTYPE_D3PCLK1;
    c.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    c.SYSCLKDivider = RCC_SYSCLK_DIV1;
    c.AHBCLKDivider = RCC_HCLK_DIV2;
    c.APB3CLKDivider = RCC_APB3_DIV2;
    c.APB1CLKDivider = RCC_APB1_DIV2;
    c.APB2CLKDivider = RCC_APB2_DIV2;
    c.APB4CLKDivider = RCC_APB4_DIV2;
    if (HAL_RCC_ClockConfig(&c, FLASH_LATENCY_4) != HAL_OK)
        return false;
    if (HAL_RCC_GetSysClockFreq() != (host ? 480000000u : 160000000u))
        return false;
    if (host) {
        RCC_PeriphCLKInitTypeDef per = {.PeriphClockSelection =
                                            RCC_PERIPHCLK_USB | RCC_PERIPHCLK_SPI6,
                                        .UsbClockSelection = RCC_USBCLKSOURCE_PLL,
                                        .Spi6ClockSelection = RCC_SPI6CLKSOURCE_PCLK4};
        if (HAL_RCCEx_PeriphCLKConfig(&per) != HAL_OK)
            return false;
        // CubeH7 v1.13.0 omits USB in HAL_RCCEx_GetPeriphCLKFreq().
        PLL1_ClocksTypeDef clocks_readback = {0};
        HAL_RCCEx_GetPLL1ClockFreq(&clocks_readback);
        if (__HAL_RCC_GET_USB_SOURCE() != RCC_USBCLKSOURCE_PLL ||
            !(RCC->PLLCFGR & RCC_PLLCFGR_DIVQ1EN) || clocks_readback.PLL1_Q_Frequency != 48000000u)
            return false;
        HAL_RCC_EnableCSS();
    }
    return true;
}
bool board_init(void) {
    __HAL_RCC_GPIOB_CLK_ENABLE();
    open_switch();
    GPIO_InitTypeDef g = {.Pin = GPIO_PIN_13,
                          .Mode = GPIO_MODE_OUTPUT_PP,
                          .Pull = GPIO_PULLDOWN,
                          .Speed = GPIO_SPEED_FREQ_LOW};
    HAL_GPIO_Init(GPIOB, &g);
    // No data cache: SRAM4 tiles are always coherent with BDMA.
    if (SCB->CCR & SCB_CCR_DC_Msk)
        return false;
    SCB_EnableICache();
    if (HAL_Init() != HAL_OK || !clocks())
        return false;
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_TIM2_CLK_ENABLE();
    __HAL_RCC_TIM5_CLK_ENABLE();
    uint32_t timer_hz = 2 * HAL_RCC_GetPCLK1Freq();
    if (timer_hz != HAL_RCC_GetHCLKFreq() || timer_hz % 10000000u)
        return false;
    TIM2->PSC = TIM5->PSC = timer_hz / 10000000u - 1;
    TIM2->ARR = UINT32_MAX;
    TIM5->ARR = GUARD - 1;
    TIM2->EGR = TIM5->EGR = TIM_EGR_UG;
    TIM5->SR = TIM2->SR = 0;
    TIM5->DIER = TIM_DIER_UIE;
    TIM2->CR1 = TIM_CR1_CEN;
#if PA0_VERIFIED
    g = (GPIO_InitTypeDef){.Pin = GPIO_PIN_0,
                           .Mode = GPIO_MODE_AF_PP,
                           .Pull = GPIO_NOPULL,
                           .Alternate = GPIO_AF1_TIM2};
    HAL_GPIO_Init(GPIOA, &g);
    TIM2->CCMR1 = TIM_CCMR1_CC1S_0;
#endif
    HAL_NVIC_SetPriority(TIM5_IRQn, 0, 0);
    HAL_NVIC_EnableIRQ(TIM5_IRQn);
    HAL_NVIC_SetPriority(TIM2_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(TIM2_IRQn);
    __HAL_RCC_USART1_CLK_ENABLE();
    g = (GPIO_InitTypeDef){.Pin = GPIO_PIN_9 | GPIO_PIN_10,
                           .Mode = GPIO_MODE_AF_PP,
                           .Pull = GPIO_PULLUP,
                           .Alternate = GPIO_AF7_USART1};
    HAL_GPIO_Init(GPIOA, &g);
    USART1->BRR = (HAL_RCC_GetPCLK2Freq() + 57600) / 115200;
    USART1->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE;
    dog.Instance = IWDG1;
    dog.Init.Prescaler = IWDG_PRESCALER_64;
    dog.Init.Window = 4095;
    dog.Init.Reload = 999;
    return HAL_IWDG_Init(&dog) == HAL_OK;
}
void watchdog_feed(void) {
    HAL_IWDG_Refresh(&dog);
}

#ifdef ROLE_BENCH
static __attribute__((noinline)) void close_switch(void) {
    GPIOB->BSRR = GPIO_PIN_13;
    __DSB();
}
static void capture_arm(unsigned up) {
    side = up;
    TIM2->CCER = 0;
    TIM2->SR = ~(TIM_SR_CC1IF | TIM_SR_CC1OF);
    if (edge_mode) {
        TIM2->CCER = TIM_CCER_CC1E | (up ? 0 : TIM_CCER_CC1P);
        TIM2->DIER |= TIM_DIER_CC1IE;
    }
}
static void drive(unsigned up) {
    capture_arm(up);
    if (!up) {
        TIM5->CNT = 0;
        TIM5->SR = 0;
        TIM5->CR1 = TIM_CR1_OPM | TIM_CR1_CEN;
    }
    uint32_t before = TIM2->CNT;
    if (up)
        open_switch();
    else
        close_switch();
    uint32_t after = TIM2->CNT;
    if (up) {
        TIM5->CR1 = 0;
        closing = false;
    } else {
        TIM2->CCR3 = before + HOLD;
        TIM2->SR = ~TIM_SR_CC3IF;
        TIM2->DIER |= TIM_DIER_CC3IE;
    }
    stamp[up].before = before;
    stamp[up].after = after;
    stamp[up].sof = sof_tick;
    stamp[up].commanded = true;
    if (after - before > 255)
        trip(CLOCK_FAULT);
}
#endif

bool schedule_switch(void *ctx, uint32_t at, bool capture) {
    (void)ctx;
#ifdef ROLE_BENCH
    uint32_t key = lock_irq();
    if (!drive_permitted() || !streaming || !sof_seen || emergency || closing ||
        (capture && !PA0_VERIFIED) || due(TIM2->CNT + 50, at)) {
        unlock_irq(key);
        return false;
    }
    stamp[0] = stamp[1] = (Stamp){0};
    edge_mode = capture;
    closing = true;
    TIM2->CCR2 = at;
    TIM2->SR = 0;
    TIM2->DIER = TIM_DIER_CC2IE;
    unlock_irq(key);
    return true;
#else
    (void)at;
    (void)capture;
    return false;
#endif
}
void TIM2_IRQHandler(void) {
#ifdef ROLE_BENCH
    uint32_t pending = TIM2->SR & TIM2->DIER;
    if (pending & TIM_SR_CC1IF) {
        uint32_t capture = TIM2->CCR1;
        TIM2->CCER = 0;
        TIM2->DIER &= ~TIM_DIER_CC1IE;
        if (TIM2->SR & TIM_SR_CC1OF) {
            trip(CLOCK_FAULT);
            return;
        }
        stamp[side].contact = capture;
        stamp[side].captured = true;
    }
    if (pending & TIM_SR_CC3IF) {
        TIM2->DIER &= ~TIM_DIER_CC3IE;
        TIM2->SR = ~TIM_SR_CC3IF;
        if (closing)
            drive(1);
    } else if (pending & TIM_SR_CC2IF) {
        TIM2->DIER &= ~TIM_DIER_CC2IE;
        TIM2->SR = ~TIM_SR_CC2IF;
        if (!closing || !streaming || emergency || TIM2->CNT - sof_tick > 2 * TICKS_MS ||
            TIM2->CNT - TIM2->CCR2 > 2000) {
            trip(CLOCK_FAULT);
            return;
        }
        // If an old USB event arrived after arming, defer without issuing a command.
        if (!ring_empty(&queue)) {
            closing = false;
            deferred = true;
            return;
        }
        drive(0);
    }
#else
    TIM2->SR = 0;
    open_switch();
#endif
}
void drain_timing(void) {
    if (deferred) {
        deferred = false;
        if (meter.state == ARMED)
            meter.state = QUIET;
    }
    for (unsigned i = 0; i < 2; i++) {
        uint32_t key = lock_irq();
        Stamp s = stamp[i];
        stamp[i].captured = stamp[i].commanded = false;
        unlock_irq(key);
        if (s.commanded && running(&meter))
            meter_command(&meter, i, s.before, s.after, s.sof);
        if (s.captured && running(&meter))
            meter_contact(&meter, i, s.contact);
    }
}
