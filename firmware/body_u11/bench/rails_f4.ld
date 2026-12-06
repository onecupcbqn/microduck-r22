ENTRY(Reset_Handler)
MEMORY {
  FLASH (rx) : ORIGIN = 0x08000000, LENGTH = 12K
  RAM (rwx) : ORIGIN = 0x20000000, LENGTH = 4K
  STACK (rw) : ORIGIN = 0x20001000, LENGTH = 2K
}
_estack = ORIGIN(STACK)+LENGTH(STACK);
_boot_store_start = 0x08003000;
SECTIONS {
  .isr_vector : { KEEP(*(.isr_vector)) } > FLASH
  .text : { *(.text*) *(.rodata*) KEEP(*(.board_config)) . = ALIGN(4); } > FLASH
  _sidata = LOADADDR(.data);
  .data : { . = ALIGN(4); _sdata = .; *(.data*) . = ALIGN(4); _edata = .; } > RAM AT> FLASH
  .bss (NOLOAD) : { . = ALIGN(4); _sbss = .;
   /* Preserve the SWD addresses used by the deployed pairing viewer. */
    . = 12; KEEP(*(.bss.ticks_ms))
    . = 16; KEEP(*(.bss.acc_irq_ms))
    . = 24; KEEP(*(.bss.gyr_irq_ms))
    . = 32; KEEP(*(.bss.board_diag))
    . = 76; KEEP(*(.bss.bench_imu))
    . = 160; KEEP(*(.bss.bench_axes))
    . = 172; KEEP(*(.bss.bench_imu_seq))
    . = 176; KEEP(*(.bss.bench_imu_valid))
    . = 177; KEEP(*(.bss.bench_imu_fault))
    . = 180; KEEP(*(.bss.bench_adc_seq))
    . = 184; KEEP(*(.bss.bench_adc_failures))
    *(.bss*) *(COMMON) . = ALIGN(4); _ebss = .; } > RAM
  .stack (NOLOAD) : { . += LENGTH(STACK); } > STACK
  /DISCARD/ : { *(.comment*) *(.ARM.exidx*) *(.ARM.extab*) }
}
ASSERT(SIZEOF(.data)+SIZEOF(.bss)<=4096,"Static RAM overlaps reserved 2KiB stack")
ASSERT(LOADADDR(.data)+SIZEOF(.data)<=0x08003000,"Application overlaps two boot-journal pages")
