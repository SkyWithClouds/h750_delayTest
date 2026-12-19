ENTRY(Reset_Handler)
MEMORY {
 FLASH (rx) : ORIGIN = 0x08000000, LENGTH = 128K
 DTCM (rwx) : ORIGIN = 0x20000000, LENGTH = 128K
 AXI (rw)   : ORIGIN = 0x24000000, LENGTH = 512K
 SRAM4 (rw) : ORIGIN = 0x38000000, LENGTH = 64K
}
_estack = ORIGIN(DTCM) + LENGTH(DTCM);
_stack_bottom = _estack - 16K;
SECTIONS {
 .isr_vector : { KEEP(*(.isr_vector)) } > FLASH
 .text : { *(.text*) *(.rodata*) KEEP(*(.init)) KEEP(*(.fini)) . = ALIGN(4); } > FLASH
 .ARM.extab : { *(.ARM.extab*) } > FLASH
 .ARM.exidx : { __exidx_start = .; *(.ARM.exidx*) __exidx_end = .; } > FLASH
 .init_array : {
   __preinit_array_start = .; KEEP(*(.preinit_array*)) __preinit_array_end = .;
   __init_array_start = .; KEEP(*(.init_array*)) __init_array_end = .;
   __fini_array_start = .; KEEP(*(.fini_array*)) __fini_array_end = .;
 } > FLASH
 .data : { . = ALIGN(4); _sdata = .; *(.data*) . = ALIGN(4); _edata = .; } > DTCM AT>FLASH
 _sidata = LOADADDR(.data);
 .bss (NOLOAD) : { . = ALIGN(8); _sbss = .; *(.bss*) *(COMMON) . = ALIGN(8); _ebss = .; end = .; _end = .; } > DTCM
 .samples (NOLOAD) : { . = ALIGN(32); KEEP(*(.samples)) } > AXI
 .lcd (NOLOAD) : { . = ALIGN(32); KEEP(*(.lcd)) } > SRAM4
 ASSERT(_ebss + 4096 <= _stack_bottom, "DTCM heap/stack overlap")
 ASSERT(SIZEOF(.samples) == 400000, "sample layout changed")
 ASSERT(SIZEOF(.lcd) == 10240, "BDMA layout changed")
}
