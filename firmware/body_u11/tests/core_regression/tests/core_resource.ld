ENTRY(_start)
MEMORY {
 FLASH (rx) : ORIGIN = 0x08000000, LENGTH = 12K
 RAM (rwx) : ORIGIN = 0x20000000, LENGTH = 4K
 STACK (rw) : ORIGIN = 0x20001000, LENGTH = 2K
}
SECTIONS {
 .text : { *(.text*) *(.rodata*) } > FLASH
 .data : { *(.data*) } > RAM AT> FLASH
 .bss (NOLOAD) : { *(.bss*) *(COMMON) } > RAM
 .stack (NOLOAD) : { . += 2048; } > STACK
 /DISCARD/ : { *(.comment*) *(.ARM.exidx*) *(.ARM.extab*) }
}
ASSERT(SIZEOF(.bss)+SIZEOF(.data)<=4096,"Core data exceeds 4K RAM before reserved 2K stack")
