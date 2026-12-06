ENTRY(ram_entry)
MEMORY {
    CODE (rwx) : ORIGIN = 0x20000000, LENGTH = 0x1200
    MAIL (rw)  : ORIGIN = 0x20001200, LENGTH = 0x100
    STACK (rw) : ORIGIN = 0x20001300, LENGTH = 0x500
}
SECTIONS {
    .vectors : { KEEP(*(.vectors)) } > CODE
    .text : { *(.text .text.*) *(.rodata .rodata.*) . = ALIGN(4); } > CODE
    .data : { *(.data .data.*) } > CODE
    .bss (NOLOAD) : {
        . = ALIGN(4); __bss_start = .; *(.bss .bss.* COMMON) . = ALIGN(4); __bss_end = .;
    } > CODE
    .mailbox (NOLOAD) : { KEEP(*(.mailbox)) } > MAIL
    __stack_top = ORIGIN(STACK) + LENGTH(STACK);
    ASSERT(SIZEOF(.data) == 0, "downloaded bytes must remain immutable")
    ASSERT(SIZEOF(.mailbox) == (DEFINED(__nine_volt_mailbox) ? 104 : 84), "mailbox ABI")
    /DISCARD/ : { *(.ARM.exidx* .ARM.extab* .eh_frame* .note*) }
}
