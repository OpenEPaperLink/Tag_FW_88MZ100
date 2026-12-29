MEMORY { R (rwx) : ORIGIN = 0x108000, LENGTH = 16k }
SECTIONS { .text : { KEEP(*(.vec)) *(.text*) *(.rodata*) *(.data*) . = ALIGN(4); } > R
 .bss (NOLOAD) : { _bss = .; *(.bss*) *(COMMON) . = ALIGN(4); _ebss = .; } > R }
