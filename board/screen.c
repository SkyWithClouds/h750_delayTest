#include "board.h"
#include "panel.h"
#include <string.h>

static SPI_HandleTypeDef spi;
static DMA_HandleTypeDef dma;
static volatile bool busy, enabled;
static uint16_t tiles[2][TILE_PIXELS] __attribute__((section(".lcd"), aligned(32)));
static View front, back;
static unsigned tile = 30, bank;
static uint32_t refresh;
#ifndef HAVE_PANEL
__attribute__((weak)) bool panel_setup(SPI_HandleTypeDef *handle) {
    (void)handle;
    return false;
}
__attribute__((weak)) bool panel_window(SPI_HandleTypeDef *handle, unsigned x, unsigned y,
                                        unsigned w, unsigned h) {
    (void)handle;
    (void)x;
    (void)y;
    (void)w;
    (void)h;
    return false;
}
#endif
void SPI6_IRQHandler(void) {
    HAL_SPI_IRQHandler(&spi);
}
void BDMA_Channel0_IRQHandler(void) {
    HAL_DMA_IRQHandler(&dma);
}
void HAL_SPI_TxCpltCallback(SPI_HandleTypeDef *handle) {
    if (handle == &spi) {
        GPIOA->BSRR = GPIO_PIN_15;
        busy = false;
    }
}
void HAL_SPI_ErrorCallback(SPI_HandleTypeDef *handle) {
    if (handle == &spi) {
        GPIOA->BSRR = GPIO_PIN_15;
        GPIOH->BSRR = GPIO_PIN_6 << 16;
        enabled = busy = false;
    }
}
void screen_init(void) {
#ifndef HAVE_PANEL
    return;
#endif
    if (!host_permitted() || HAL_RCCEx_GetPeriphCLKFreq(RCC_PERIPHCLK_SPI6) != 120000000u)
        return;
    __HAL_RCC_GPIOG_CLK_ENABLE();
    __HAL_RCC_GPIOH_CLK_ENABLE();
    __HAL_RCC_SPI6_CLK_ENABLE();
    __HAL_RCC_BDMA_CLK_ENABLE();
    GPIOH->BSRR = GPIO_PIN_6 << 16;
    GPIOA->BSRR = GPIO_PIN_15;
    GPIO_InitTypeDef g = {
        .Pin = GPIO_PIN_6, .Mode = GPIO_MODE_OUTPUT_PP, .Speed = GPIO_SPEED_FREQ_HIGH};
    HAL_GPIO_Init(GPIOH, &g);
    g.Pin = GPIO_PIN_15;
    HAL_GPIO_Init(GPIOA, &g);
    g.Pin = GPIO_PIN_12;
    HAL_GPIO_Init(GPIOG, &g);
    g.Pin = GPIO_PIN_13 | GPIO_PIN_14;
    g.Mode = GPIO_MODE_AF_PP;
    g.Alternate = GPIO_AF5_SPI6;
    HAL_GPIO_Init(GPIOG, &g);
    spi.Instance = SPI6;
    spi.Init.Mode = SPI_MODE_MASTER;
    spi.Init.Direction = SPI_DIRECTION_2LINES_TXONLY;
    spi.Init.DataSize = SPI_DATASIZE_8BIT;
    spi.Init.NSS = SPI_NSS_SOFT;
    spi.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_4;
    spi.Init.FifoThreshold = SPI_FIFO_THRESHOLD_01DATA;
    spi.Init.MasterKeepIOState = SPI_MASTER_KEEP_IO_STATE_ENABLE;
    dma.Instance = BDMA_Channel0;
    dma.Init.Request = BDMA_REQUEST_SPI6_TX;
    dma.Init.Direction = DMA_MEMORY_TO_PERIPH;
    dma.Init.MemInc = DMA_MINC_ENABLE;
    dma.Init.PeriphDataAlignment = DMA_PDATAALIGN_BYTE;
    dma.Init.MemDataAlignment = DMA_MDATAALIGN_BYTE;
    dma.Init.Mode = DMA_NORMAL;
    dma.Init.Priority = DMA_PRIORITY_LOW;
    if (HAL_SPI_Init(&spi) != HAL_OK || HAL_DMA_Init(&dma) != HAL_OK)
        return;
    __HAL_LINKDMA(&spi, hdmatx, dma);
    HAL_NVIC_SetPriority(SPI6_IRQn, 6, 0);
    HAL_NVIC_EnableIRQ(SPI6_IRQn);
    HAL_NVIC_SetPriority(BDMA_Channel0_IRQn, 6, 0);
    HAL_NVIC_EnableIRQ(BDMA_Channel0_IRQn);
    if (!panel_setup(&spi))
        return;
    memset(&front, 0xff, sizeof front);
    refresh = HAL_GetTick() - 200;
    GPIOH->BSRR = GPIO_PIN_6;
    enabled = true;
}

void screen_service(void) {
    if (!enabled || busy)
        return;
    if (tile == 30) {
        uint32_t now = HAL_GetTick();
        if (now - refresh < 200)
            return;
        refresh = now;
        tile = 0;
        view_build(&back, &meter, &poller);
    }
    while (tile < 30) {
        unsigned row = tile / 2;
        if (!(tile & 1) && !memcmp(front.row[row], back.row[row], TEXT_W + 1)) {
            tile += 2;
            continue;
        }
        uint16_t *px = tiles[bank];
        bank ^= 1;
        draw_tile(px, &back, tile);
        for (unsigned i = 0; i < TILE_PIXELS; i++)
            px[i] = __REV16(px[i]);
        GPIOA->BSRR = GPIO_PIN_15 << 16;
        if (!panel_window(&spi, 0, tile * 8, 320, 8)) {
            HAL_SPI_ErrorCallback(&spi);
            return;
        }
        GPIOG->BSRR = GPIO_PIN_12;
        __DSB();
        busy = true;
        if (HAL_SPI_Transmit_DMA(&spi, (uint8_t *)px, sizeof tiles[0]) != HAL_OK) {
            HAL_SPI_ErrorCallback(&spi);
            return;
        }
        if (tile & 1)
            memcpy(front.row[row], back.row[row], TEXT_W + 1);
        tile++;
        return;
    }
}
