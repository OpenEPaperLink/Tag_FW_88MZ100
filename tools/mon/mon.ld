MEMORY { R (rwx) : ORIGIN = 0x100000, LENGTH = 12k }
SECTIONS { .text : { KEEP(*(.vec)) *(.text*) *(.rodata*) *(.data*) . = ALIGN(4); } > R
 .bss (NOLOAD) : { _bss = .; *(.bss*) *(COMMON) . = ALIGN(4); _ebss = .; } > R }
