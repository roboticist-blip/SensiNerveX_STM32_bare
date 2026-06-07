/**
 * @file    STM32F405RGTx_FLASH.ld
 * @brief   Linker script for STM32F405RGT6
 *
 * Memory Map (STM32F405RGT6):
 *   FLASH : 1024 KB @ 0x08000000  (code + read-only data + ccmram init)
 *   SRAM1 : 112 KB  @ 0x20000000  (stack, heap, .data, .bss, FatFS buffers)
 *   SRAM2 : 16 KB   @ 0x2001C000  (overflow / feature buffers)
 *   CCM   : 64 KB   @ 0x10000000  (ML weights/gradients, time-critical)
 *
 * The .ccmram section is initialised from FLASH at startup (by startup.s).
 * CCM SRAM is NOT accessible by DMA – safe for pure CPU ML computation.
 *
 * Minimum stack: 8 KB (reserved at top of SRAM1)
 * Minimum heap:  4 KB
 */

ENTRY(Reset_Handler)

/* Highest address of the user mode stack */
_stack_top = ORIGIN(SRAM1) + LENGTH(SRAM1);

MEMORY
{
    FLASH (rx)  : ORIGIN = 0x08000000, LENGTH = 1024K
    SRAM1 (rwx) : ORIGIN = 0x20000000, LENGTH = 112K
    SRAM2 (rwx) : ORIGIN = 0x2001C000, LENGTH = 16K
    CCM   (rwx) : ORIGIN = 0x10000000, LENGTH = 64K
}

SECTIONS
{
    /* --------------------------------------------------------
     * Interrupt Vector Table (must be at FLASH origin)
     * -------------------------------------------------------- */
    .isr_vector :
    {
        . = ALIGN(4);
        KEEP(*(.isr_vector))
        . = ALIGN(4);
    } > FLASH

    /* --------------------------------------------------------
     * Code and read-only data
     * -------------------------------------------------------- */
    .text :
    {
        . = ALIGN(4);
        *(.text)
        *(.text*)
        *(.glue_7)
        *(.glue_7t)
        *(.eh_frame)
        KEEP(*(.init))
        KEEP(*(.fini))
        . = ALIGN(4);
        _etext = .;
    } > FLASH

    /* --------------------------------------------------------
     * Constants (rodata) in FLASH
     * -------------------------------------------------------- */
    .rodata :
    {
        . = ALIGN(4);
        *(.rodata)
        *(.rodata*)
        . = ALIGN(4);
    } > FLASH

    /* ARM exception handling tables */
    .ARM.extab :
    {
        *(.ARM.extab* .gnu.linkonce.armextab.*)
    } > FLASH

    .ARM :
    {
        __exidx_start = .;
        *(.ARM.exidx*)
        __exidx_end = .;
    } > FLASH

    .preinit_array :
    {
        PROVIDE_HIDDEN(__preinit_array_start = .);
        KEEP(*(.preinit_array*))
        PROVIDE_HIDDEN(__preinit_array_end = .);
    } > FLASH

    .init_array :
    {
        PROVIDE_HIDDEN(__init_array_start = .);
        KEEP(*(SORT(.init_array.*)))
        KEEP(*(.init_array*))
        PROVIDE_HIDDEN(__init_array_end = .);
    } > FLASH

    .fini_array :
    {
        PROVIDE_HIDDEN(__fini_array_start = .);
        KEEP(*(SORT(.fini_array.*)))
        KEEP(*(.fini_array*))
        PROVIDE_HIDDEN(__fini_array_end = .);
    } > FLASH

    /* --------------------------------------------------------
     * .data section: initialized variables (VMA=SRAM, LMA=FLASH)
     * -------------------------------------------------------- */
    _sidata = LOADADDR(.data);

    .data :
    {
        . = ALIGN(4);
        _sdata = .;
        *(.data)
        *(.data*)
        . = ALIGN(4);
        _edata = .;
    } > SRAM1 AT > FLASH

    /* --------------------------------------------------------
     * .ccmram section: ML weights & gradients (VMA=CCM, LMA=FLASH)
     * Copied by startup.s before main().
     * NOT DMA-accessible – CPU only.
     * -------------------------------------------------------- */
    _siccmram = LOADADDR(.ccmram);

    .ccmram :
    {
        . = ALIGN(4);
        _sccmram = .;
        *(.ccmram)
        *(.ccmram*)
        . = ALIGN(4);
        _eccmram = .;
    } > CCM AT > FLASH

    /* --------------------------------------------------------
     * .bss: zero-initialised variables
     * -------------------------------------------------------- */
    .bss :
    {
        . = ALIGN(4);
        _sbss = .;
        __bss_start__ = _sbss;
        *(.bss)
        *(.bss*)
        *(COMMON)
        . = ALIGN(4);
        _ebss = .;
        __bss_end__ = _ebss;
    } > SRAM1

    /* --------------------------------------------------------
     * Heap
     * -------------------------------------------------------- */
    ._heap :
    {
        . = ALIGN(8);
        PROVIDE(end = .);
        PROVIDE(_end = .);
        . = . + 0x1000;             /* 4 KB minimum heap              */
        . = ALIGN(8);
    } > SRAM1

    /* --------------------------------------------------------
     * Large feature/label ring buffers
     *
     * These buffers are tagged .sram2 in source, but the current
     * footprint exceeds the 16 KB physical SRAM2 block, so they are
     * placed in SRAM1.
     * -------------------------------------------------------- */
    .sram2 (NOLOAD) :
    {
        . = ALIGN(4);
        *(.sram2)
        *(.sram2*)
        . = ALIGN(4);
        _esram1_sections = .;
    } > SRAM1

    /* --------------------------------------------------------
     * Stack check: ensure we don't overflow SRAM1
     * -------------------------------------------------------- */
    PROVIDE(_stack_top = ORIGIN(SRAM1) + LENGTH(SRAM1));

    /* Verify minimum stack: 8 KB */
    _Min_Stack_Size = 0x2000;
    ASSERT((_stack_top - ALIGN(_esram1_sections + _Min_Stack_Size, 8)) >= 0, "ERROR: Stack would overflow into SRAM1 data!")

    /* Verify CCM usage */
    ASSERT((_eccmram - _sccmram) <= LENGTH(CCM), "ERROR: .ccmram section exceeds CCM SRAM size!")

    /* Discard debug/exception table sections to save flash */
    /DISCARD/ :
    {
        libc.a(*)
        libm.a(*)
        libgcc.a(*)
    }

    .ARM.attributes 0 :
    {
        *(.ARM.attributes)
    }
}
