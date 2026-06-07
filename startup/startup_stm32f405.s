/**
 * @file    startup_stm32f405.s
 * @brief   STM32F405RGT6 startup – Vector table + Reset handler (ARM Thumb-2)
 *
 * Responsibilities:
 *   1. Define the vector table at flash origin (0x08000000)
 *   2. Zero .bss section
 *   3. Copy .data section from flash to SRAM
 *   4. Copy .ccmram section from flash to CCM SRAM
 *   5. Call SystemInit() for clocks
 *   6. Call main()
 *   7. Loop forever if main() returns
 *
 * Built with: arm-none-eabi-gcc -mthumb -mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=hard
 */

    .syntax unified
    .cpu cortex-m4
    .fpu fpv4-sp-d16
    .thumb

/* ============================================================
 * Stack top – defined in linker script
 * ============================================================ */
    .global _stack_top

/* ============================================================
 * External symbols
 * ============================================================ */
    .extern SystemInit
    .extern main

/* ============================================================
 * Linker script symbols for section copy
 * ============================================================ */
    .extern _sdata          /* start of .data in SRAM             */
    .extern _edata          /* end   of .data in SRAM             */
    .extern _sidata         /* start of .data LMA in FLASH        */
    .extern _sbss           /* start of .bss                      */
    .extern _ebss           /* end   of .bss                      */
    .extern _sccmram        /* start of .ccmram in CCM SRAM       */
    .extern _eccmram        /* end   of .ccmram in CCM SRAM       */
    .extern _siccmram       /* start of .ccmram LMA in FLASH      */

/* ============================================================
 * VECTOR TABLE
 * ============================================================ */
    .section .isr_vector, "a", %progbits
    .type  g_pfnVectors, %object
    .size  g_pfnVectors, .-g_pfnVectors

g_pfnVectors:
    .word  _stack_top                   /* 0: Stack pointer initial value      */
    .word  Reset_Handler                /* 1: Reset                            */
    .word  NMI_Handler                  /* 2: NMI                              */
    .word  HardFault_Handler            /* 3: Hard Fault                       */
    .word  MemManage_Handler            /* 4: MPU Fault                        */
    .word  BusFault_Handler             /* 5: Bus Fault                        */
    .word  UsageFault_Handler           /* 6: Usage Fault                      */
    .word  0                            /* 7: Reserved                         */
    .word  0                            /* 8: Reserved                         */
    .word  0                            /* 9: Reserved                         */
    .word  0                            /* 10: Reserved                        */
    .word  SVC_Handler                  /* 11: SVCall                          */
    .word  DebugMon_Handler             /* 12: Debug Monitor                   */
    .word  0                            /* 13: Reserved                        */
    .word  PendSV_Handler               /* 14: PendSV                          */
    .word  SysTick_Handler              /* 15: SysTick                         */
    /* External Interrupts (IRQ0 – IRQ81) */
    .word  Default_Handler              /* IRQ0:  WWDG                         */
    .word  Default_Handler              /* IRQ1:  PVD                          */
    .word  Default_Handler              /* IRQ2:  TAMP_STAMP                   */
    .word  Default_Handler              /* IRQ3:  RTC_WKUP                     */
    .word  Default_Handler              /* IRQ4:  FLASH                        */
    .word  Default_Handler              /* IRQ5:  RCC                          */
    .word  EXTI0_IRQHandler             /* IRQ6:  EXTI0  (User button)         */
    .word  Default_Handler              /* IRQ7:  EXTI1                        */
    .word  Default_Handler              /* IRQ8:  EXTI2                        */
    .word  Default_Handler              /* IRQ9:  EXTI3                        */
    .word  Default_Handler              /* IRQ10: EXTI4                        */
    .word  Default_Handler              /* IRQ11: DMA1_Stream0                 */
    .word  Default_Handler              /* IRQ12: DMA1_Stream1                 */
    .word  Default_Handler              /* IRQ13: DMA1_Stream2                 */
    .word  Default_Handler              /* IRQ14: DMA1_Stream3                 */
    .word  Default_Handler              /* IRQ15: DMA1_Stream4                 */
    .word  Default_Handler              /* IRQ16: DMA1_Stream5                 */
    .word  Default_Handler              /* IRQ17: DMA1_Stream6                 */
    .word  Default_Handler              /* IRQ18: ADC                          */
    .word  Default_Handler              /* IRQ19: CAN1_TX                      */
    .word  Default_Handler              /* IRQ20: CAN1_RX0                     */
    .word  Default_Handler              /* IRQ21: CAN1_RX1                     */
    .word  Default_Handler              /* IRQ22: CAN1_SCE                     */
    .word  Default_Handler              /* IRQ23: EXTI9_5                      */
    .word  Default_Handler              /* IRQ24: TIM1_BRK_TIM9                */
    .word  Default_Handler              /* IRQ25: TIM1_UP_TIM10                */
    .word  Default_Handler              /* IRQ26: TIM1_TRG_COM_TIM11           */
    .word  Default_Handler              /* IRQ27: TIM1_CC                      */
    .word  TIM2_IRQHandler              /* IRQ28: TIM2  (sample timer)         */
    .word  Default_Handler              /* IRQ29: TIM3                         */
    .word  Default_Handler              /* IRQ30: TIM4                         */
    .word  Default_Handler              /* IRQ31: I2C1_EV                      */
    .word  Default_Handler              /* IRQ32: I2C1_ER                      */
    .word  Default_Handler              /* IRQ33: I2C2_EV                      */
    .word  Default_Handler              /* IRQ34: I2C2_ER                      */
    .word  Default_Handler              /* IRQ35: SPI1                         */
    .word  Default_Handler              /* IRQ36: SPI2                         */
    .word  Default_Handler              /* IRQ37: USART1                       */
    .word  USART2_IRQHandler            /* IRQ38: USART2 (debug/telemetry)     */
    .word  USART3_IRQHandler            /* IRQ39: USART3 (federation)          */
    .word  Default_Handler              /* IRQ40: EXTI15_10                    */
    .word  Default_Handler              /* IRQ41: RTC_Alarm                    */
    .word  Default_Handler              /* IRQ42: OTG_FS_WKUP                  */
    .word  Default_Handler              /* IRQ43: TIM8_BRK_TIM12               */
    .word  Default_Handler              /* IRQ44: TIM8_UP_TIM13                */
    .word  Default_Handler              /* IRQ45: TIM8_TRG_COM_TIM14           */
    .word  Default_Handler              /* IRQ46: TIM8_CC                      */
    .word  Default_Handler              /* IRQ47: DMA1_Stream7                 */
    .word  Default_Handler              /* IRQ48: FSMC                         */
    .word  Default_Handler              /* IRQ49: SDIO                         */
    .word  Default_Handler              /* IRQ50: TIM5                         */
    .word  Default_Handler              /* IRQ51: SPI3                         */
    .word  Default_Handler              /* IRQ52: UART4                        */
    .word  Default_Handler              /* IRQ53: UART5                        */
    .word  Default_Handler              /* IRQ54: TIM6_DAC                     */
    .word  Default_Handler              /* IRQ55: TIM7                         */
    .word  Default_Handler              /* IRQ56: DMA2_Stream0                 */
    .word  Default_Handler              /* IRQ57: DMA2_Stream1                 */
    .word  Default_Handler              /* IRQ58: DMA2_Stream2                 */
    .word  Default_Handler              /* IRQ59: DMA2_Stream3                 */
    .word  Default_Handler              /* IRQ60: DMA2_Stream4                 */
    .word  Default_Handler              /* IRQ61: ETH                          */
    .word  Default_Handler              /* IRQ62: ETH_WKUP                     */
    .word  Default_Handler              /* IRQ63: CAN2_TX                      */
    .word  Default_Handler              /* IRQ64: CAN2_RX0                     */
    .word  Default_Handler              /* IRQ65: CAN2_RX1                     */
    .word  Default_Handler              /* IRQ66: CAN2_SCE                     */
    .word  Default_Handler              /* IRQ67: OTG_FS                       */
    .word  Default_Handler              /* IRQ68: DMA2_Stream5                 */
    .word  Default_Handler              /* IRQ69: DMA2_Stream6                 */
    .word  Default_Handler              /* IRQ70: DMA2_Stream7                 */
    .word  Default_Handler              /* IRQ71: USART6                       */
    .word  Default_Handler              /* IRQ72: I2C3_EV                      */
    .word  Default_Handler              /* IRQ73: I2C3_ER                      */
    .word  Default_Handler              /* IRQ74: OTG_HS_EP1_OUT               */
    .word  Default_Handler              /* IRQ75: OTG_HS_EP1_IN                */
    .word  Default_Handler              /* IRQ76: OTG_HS_WKUP                  */
    .word  Default_Handler              /* IRQ77: OTG_HS                       */
    .word  Default_Handler              /* IRQ78: DCMI                         */
    .word  Default_Handler              /* IRQ79: CRYP                         */
    .word  Default_Handler              /* IRQ80: HASH_RNG                     */
    .word  Default_Handler              /* IRQ81: FPU                          */

/* ============================================================
 * Reset Handler
 * ============================================================ */
    .section .text.Reset_Handler
    .weak   Reset_Handler
    .type   Reset_Handler, %function
Reset_Handler:
    /* Disable interrupts at startup */
    cpsid   i

    /* Enable FPU: set CP10 and CP11 full access in CPACR */
    ldr     r0, =0xE000ED88         /* SCB->CPACR                 */
    ldr     r1, [r0]
    orr     r1, r1, #(0xF << 20)    /* CP10/CP11 = full access    */
    str     r1, [r0]
    dsb
    isb

    /* Copy .data from FLASH to SRAM */
    ldr     r0, =_sdata
    ldr     r1, =_edata
    ldr     r2, =_sidata
    movs    r3, #0
    b       LoopCopyDataInit

CopyDataInit:
    ldr     r4, [r2, r3]
    str     r4, [r0, r3]
    adds    r3, r3, #4

LoopCopyDataInit:
    adds    r4, r0, r3
    cmp     r4, r1
    bcc     CopyDataInit

    /* Zero-fill .bss */
    ldr     r2, =_sbss
    ldr     r4, =_ebss
    movs    r3, #0
    b       LoopFillZerobss

FillZerobss:
    str     r3, [r2]
    adds    r2, r2, #4

LoopFillZerobss:
    cmp     r2, r4
    bcc     FillZerobss

    /* Copy .ccmram from FLASH to CCM SRAM */
    ldr     r0, =_sccmram
    ldr     r1, =_eccmram
    ldr     r2, =_siccmram
    movs    r3, #0
    b       LoopCopyCCMInit

CopyCCMInit:
    ldr     r4, [r2, r3]
    str     r4, [r0, r3]
    adds    r3, r3, #4

LoopCopyCCMInit:
    adds    r4, r0, r3
    cmp     r4, r1
    bcc     CopyCCMInit

    /* Call SystemInit (clocks, flash wait states) */
    bl      SystemInit

    /* Call main. main() enables interrupts after peripheral init. */
    bl      main

    /* Infinite loop if main returns */
LoopForever:
    b       LoopForever

    .size Reset_Handler, .-Reset_Handler

/* ============================================================
 * Default / Weak Handlers
 * ============================================================ */
    .section .text.Default_Handler, "ax", %progbits
Default_Handler:
Infinite_Loop:
    b       Infinite_Loop
    .size Default_Handler, .-Default_Handler

    /* Weak aliases – override in C by defining the function */
    .weak NMI_Handler
    .thumb_set NMI_Handler, Default_Handler

    .weak HardFault_Handler
    .thumb_set HardFault_Handler, Default_Handler

    .weak MemManage_Handler
    .thumb_set MemManage_Handler, Default_Handler

    .weak BusFault_Handler
    .thumb_set BusFault_Handler, Default_Handler

    .weak UsageFault_Handler
    .thumb_set UsageFault_Handler, Default_Handler

    .weak SVC_Handler
    .thumb_set SVC_Handler, Default_Handler

    .weak DebugMon_Handler
    .thumb_set DebugMon_Handler, Default_Handler

    .weak PendSV_Handler
    .thumb_set PendSV_Handler, Default_Handler

    .weak SysTick_Handler
    .thumb_set SysTick_Handler, Default_Handler

    .weak TIM2_IRQHandler
    .thumb_set TIM2_IRQHandler, Default_Handler

    .weak USART2_IRQHandler
    .thumb_set USART2_IRQHandler, Default_Handler

    .weak USART3_IRQHandler
    .thumb_set USART3_IRQHandler, Default_Handler

    .weak EXTI0_IRQHandler
    .thumb_set EXTI0_IRQHandler, Default_Handler

/* End of startup file */
