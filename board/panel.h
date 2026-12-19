#pragma once
#include "stm32h7xx_hal.h"
#include <stdbool.h>
// Adapter must verify the module, own the vendor's initialization sequence,
// set RGB565 landscape and issue the vendor RAM-write command per window.
// The driver asserts PA15 before window() and sends high byte first after it returns.
bool panel_setup(SPI_HandleTypeDef *spi);
bool panel_window(SPI_HandleTypeDef *spi, unsigned x, unsigned y, unsigned w, unsigned h);
