#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
path=.local/cube
if [ ! -d "$path/.git" ]; then
    git clone --depth 1 --single-branch --branch v1.13.0 --filter=blob:none --sparse \
        https://github.com/STMicroelectronics/STM32CubeH7.git "$path"
fi
cd "$path"
test "$(git rev-parse HEAD)" = 5abb9764b32e11a6557b90bf39531528019b5761
git sparse-checkout set Drivers/CMSIS/Include
git submodule update --init --jobs 3 --depth 1 Drivers/STM32H7xx_HAL_Driver \
    Drivers/CMSIS/Device/ST/STM32H7xx Middlewares/ST/STM32_USB_Host_Library
git submodule status -- Drivers/STM32H7xx_HAL_Driver Drivers/CMSIS/Device/ST/STM32H7xx Middlewares/ST/STM32_USB_Host_Library
