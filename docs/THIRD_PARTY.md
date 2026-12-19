# STM32H750 binary notices

The target firmware uses the following upstream components in their original form.
The portable replay executables build independently of the ST SDK.

- STM32CubeH7 v1.13.0, STM32H7 HAL and LL. Copyright (c) 2017 STMicroelectronics.
- CMSIS Device STM32H7. Copyright (c) 2017 STMicroelectronics.
- CMSIS Core. Copyright (c) 2009–2021 Arm Limited.
- STM32 USB Host middleware. Copyright (c) 2015, 2018 STMicroelectronics.

Refer to the accompanying HAL, CMSIS, Device and USB Host notices when using the binary.
The USB Host component is intended for use with ST devices under its supplied SLA0044.
The compiler runtime and Newlib have their own notices. Keep these with the distributed build.
