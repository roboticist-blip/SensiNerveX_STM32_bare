/**
 * @file    stm32f405_regs.h
 * @brief   STM32F405RGT6 Peripheral Register Definitions (Bare-Metal CMSIS-lite)
 *
 * Complete register map for all peripherals used in SensiNerveX v2.0.
 * Based on STM32F405/F407 Reference Manual (RM0090 Rev 19).
 *
 * No HAL. No middleware. Just the metal.
 */

#ifndef STM32F405_REGS_H
#define STM32F405_REGS_H

#include <stdint.h>

/* ============================================================
 * CORE Cortex-M4 Peripherals
 * ============================================================ */
#define SCS_BASE        0xE000E000UL
#define SYSTICK_BASE    (SCS_BASE + 0x0010UL)
#define NVIC_BASE       (SCS_BASE + 0x0100UL)
#define SCB_BASE        (SCS_BASE + 0x0D00UL)
#define DWT_BASE        0xE0001000UL
#define FPU_BASE        (SCS_BASE + 0xF000UL + 0x34UL)

typedef struct {
    volatile uint32_t CTRL;
    volatile uint32_t LOAD;
    volatile uint32_t VAL;
    volatile uint32_t CALIB;
} SysTick_Type;

typedef struct {
    volatile uint32_t ISER[8];
    uint32_t RESERVED0[24];
    volatile uint32_t ICER[8];
    uint32_t RESERVED1[24];
    volatile uint32_t ISPR[8];
    uint32_t RESERVED2[24];
    volatile uint32_t ICPR[8];
    uint32_t RESERVED3[24];
    volatile uint32_t IABR[8];
    uint32_t RESERVED4[56];
    volatile uint8_t  IP[240];
    uint32_t RESERVED5[644];
    volatile uint32_t STIR;
} NVIC_Type;

typedef struct {
    volatile uint32_t CPUID;
    volatile uint32_t ICSR;
    volatile uint32_t VTOR;
    volatile uint32_t AIRCR;
    volatile uint32_t SCR;
    volatile uint32_t CCR;
    volatile uint8_t  SHP[12];
    volatile uint32_t SHCSR;
    volatile uint32_t CFSR;
    volatile uint32_t HFSR;
    volatile uint32_t DFSR;
    volatile uint32_t MMFAR;
    volatile uint32_t BFAR;
    volatile uint32_t AFSR;
    volatile uint32_t PFR[2];
    volatile uint32_t DFR;
    volatile uint32_t ADR;
    volatile uint32_t MMFR[4];
    volatile uint32_t ISAR[5];
    uint32_t RESERVED0[5];
    volatile uint32_t CPACR;
} SCB_Type;

typedef struct {
    volatile uint32_t CTRL;
    volatile uint32_t CYCCNT;
    volatile uint32_t CPICNT;
    volatile uint32_t EXCCNT;
    volatile uint32_t SLEEPCNT;
    volatile uint32_t LSUCNT;
    volatile uint32_t FOLDCNT;
    volatile uint32_t PCSR;
} DWT_Type;

#define SYSTICK     ((SysTick_Type *)  SYSTICK_BASE)
#define NVIC        ((NVIC_Type *)     NVIC_BASE)
#define SCB         ((SCB_Type *)      SCB_BASE)
#define DWT         ((DWT_Type *)      DWT_BASE)

/* SysTick bits */
#define SYSTICK_CTRL_ENABLE     (1UL << 0)
#define SYSTICK_CTRL_TICKINT    (1UL << 1)
#define SYSTICK_CTRL_CLKSOURCE  (1UL << 2)
#define SYSTICK_CTRL_COUNTFLAG  (1UL << 16)

/* DWT bits */
#define DWT_CTRL_CYCCNTENA      (1UL << 0)
#define CoreDebug_DEMCR         (*(volatile uint32_t*)(0xE000EDFCUL))
#define CoreDebug_DEMCR_TRCENA  (1UL << 24)

/* NVIC helpers */
#define NVIC_IRQ_ENABLE(irq)    (NVIC->ISER[(irq) >> 5] = (1UL << ((irq) & 0x1F)))
#define NVIC_IRQ_DISABLE(irq)   (NVIC->ICER[(irq) >> 5] = (1UL << ((irq) & 0x1F)))
#define NVIC_SET_PRIORITY(irq, p) (NVIC->IP[irq] = (uint8_t)((p) << 4))

/* IRQ numbers (STM32F405) */
#define IRQ_USART2              38
#define IRQ_USART3              39
#define IRQ_SPI1                35
#define IRQ_I2C1_EV             31
#define IRQ_I2C1_ER             32
#define IRQ_TIM2                28
#define IRQ_TIM3                29
#define IRQ_TIM4                30
#define IRQ_EXTI0               6
#define IRQ_DMA1_STREAM5        16
#define IRQ_DMA1_STREAM6        17
#define IRQ_DMA2_STREAM0        56
#define IRQ_DMA2_STREAM3        59

/* ============================================================
 * FLASH
 * ============================================================ */
#define FLASH_BASE      0x40023C00UL
typedef struct {
    volatile uint32_t ACR;
    volatile uint32_t KEYR;
    volatile uint32_t OPTKEYR;
    volatile uint32_t SR;
    volatile uint32_t CR;
    volatile uint32_t OPTCR;
} FLASH_Type;
#define FLASH           ((FLASH_Type *) FLASH_BASE)
#define FLASH_ACR_LATENCY_5WS   (5UL << 0)
#define FLASH_ACR_PRFTEN        (1UL << 8)
#define FLASH_ACR_ICEN          (1UL << 9)
#define FLASH_ACR_DCEN          (1UL << 10)

/* ============================================================
 * POWER CONTROL (PWR)
 * ============================================================ */
#define PWR_BASE        0x40007000UL
typedef struct {
    volatile uint32_t CR;
    volatile uint32_t CSR;
} PWR_Type;
#define PWR             ((PWR_Type *) PWR_BASE)
#define PWR_CR_VOS      (1UL << 14)   /* Voltage scaling for 168 MHz */

/* ============================================================
 * RCC – Reset and Clock Control
 * ============================================================ */
#define RCC_BASE        0x40023800UL
typedef struct {
    volatile uint32_t CR;
    volatile uint32_t PLLCFGR;
    volatile uint32_t CFGR;
    volatile uint32_t CIR;
    volatile uint32_t AHB1RSTR;
    volatile uint32_t AHB2RSTR;
    volatile uint32_t AHB3RSTR;
    uint32_t RESERVED0;
    volatile uint32_t APB1RSTR;
    volatile uint32_t APB2RSTR;
    uint32_t RESERVED1[2];
    volatile uint32_t AHB1ENR;
    volatile uint32_t AHB2ENR;
    volatile uint32_t AHB3ENR;
    uint32_t RESERVED2;
    volatile uint32_t APB1ENR;
    volatile uint32_t APB2ENR;
    uint32_t RESERVED3[2];
    volatile uint32_t AHB1LPENR;
    volatile uint32_t AHB2LPENR;
    volatile uint32_t AHB3LPENR;
    uint32_t RESERVED4;
    volatile uint32_t APB1LPENR;
    volatile uint32_t APB2LPENR;
    uint32_t RESERVED5[2];
    volatile uint32_t BDCR;
    volatile uint32_t CSR;
    uint32_t RESERVED6[2];
    volatile uint32_t SSCGR;
    volatile uint32_t PLLI2SCFGR;
} RCC_Type;
#define RCC             ((RCC_Type *) RCC_BASE)

/* RCC_CR bits */
#define RCC_CR_HSION    (1UL << 0)
#define RCC_CR_HSIRDY   (1UL << 1)
#define RCC_CR_HSEON    (1UL << 16)
#define RCC_CR_HSERDY   (1UL << 17)
#define RCC_CR_PLLON    (1UL << 24)
#define RCC_CR_PLLRDY   (1UL << 25)

/* RCC_CFGR bits */
#define RCC_CFGR_SW_PLL     (0x2UL << 0)
#define RCC_CFGR_SWS_PLL    (0x2UL << 2)
#define RCC_CFGR_SWS_MASK   (0x3UL << 2)
/* APB prescalers */
#define RCC_CFGR_PPRE1_DIV4 (0x5UL << 10)
#define RCC_CFGR_PPRE2_DIV2 (0x4UL << 13)

/* AHB1ENR bits */
#define RCC_AHB1ENR_GPIOAEN (1UL << 0)
#define RCC_AHB1ENR_GPIOBEN (1UL << 1)
#define RCC_AHB1ENR_GPIOCEN (1UL << 2)
#define RCC_AHB1ENR_GPIODEN (1UL << 3)
#define RCC_AHB1ENR_DMA1EN  (1UL << 21)
#define RCC_AHB1ENR_DMA2EN  (1UL << 22)

/* APB1ENR bits */
#define RCC_APB1ENR_TIM2EN    (1UL << 0)
#define RCC_APB1ENR_TIM3EN    (1UL << 1)
#define RCC_APB1ENR_TIM4EN    (1UL << 2)
#define RCC_APB1ENR_USART2EN  (1UL << 17)
#define RCC_APB1ENR_USART3EN  (1UL << 18)
#define RCC_APB1ENR_I2C1EN    (1UL << 21)
#define RCC_APB1ENR_PWREN     (1UL << 28)

/* APB2ENR bits */
#define RCC_APB2ENR_SPI1EN    (1UL << 12)
#define RCC_APB2ENR_SYSCFGEN  (1UL << 14)

/* ============================================================
 * GPIO
 * ============================================================ */
#define GPIOA_BASE      0x40020000UL
#define GPIOB_BASE      0x40020400UL
#define GPIOC_BASE      0x40020800UL
#define GPIOD_BASE      0x40020C00UL

typedef struct {
    volatile uint32_t MODER;
    volatile uint32_t OTYPER;
    volatile uint32_t OSPEEDR;
    volatile uint32_t PUPDR;
    volatile uint32_t IDR;
    volatile uint32_t ODR;
    volatile uint32_t BSRR;
    volatile uint32_t LCKR;
    volatile uint32_t AFR[2];     /* AFR[0]=AFRL, AFR[1]=AFRH */
} GPIO_Type;

#define GPIOA           ((GPIO_Type *) GPIOA_BASE)
#define GPIOB           ((GPIO_Type *) GPIOB_BASE)
#define GPIOC           ((GPIO_Type *) GPIOC_BASE)
#define GPIOD           ((GPIO_Type *) GPIOD_BASE)

/* GPIO MODER values (2 bits per pin) */
#define GPIO_MODE_INPUT     0x0
#define GPIO_MODE_OUTPUT    0x1
#define GPIO_MODE_AF        0x2
#define GPIO_MODE_ANALOG    0x3

/* GPIO OTYPER */
#define GPIO_OTYPE_PP       0   /* Push-pull  */
#define GPIO_OTYPE_OD       1   /* Open-drain */

/* GPIO OSPEEDR */
#define GPIO_SPEED_LOW      0x0
#define GPIO_SPEED_MEDIUM   0x1
#define GPIO_SPEED_FAST     0x2
#define GPIO_SPEED_HIGH     0x3

/* GPIO PUPDR */
#define GPIO_PUPD_NONE      0x0
#define GPIO_PUPD_PU        0x1
#define GPIO_PUPD_PD        0x2

/* Alternate functions */
#define GPIO_AF4_I2C1       4
#define GPIO_AF5_SPI1       5
#define GPIO_AF7_USART2     7
#define GPIO_AF7_USART3     7

/* Helper macros */
#define GPIO_SET(port, pin)     ((port)->BSRR = (1UL << (pin)))
#define GPIO_CLR(port, pin)     ((port)->BSRR = (1UL << ((pin) + 16)))
#define GPIO_TOGGLE(port, pin)  ((port)->ODR ^= (1UL << (pin)))
#define GPIO_READ(port, pin)    (((port)->IDR >> (pin)) & 1UL)

/* Set pin mode (2-bit field) */
#define GPIO_SET_MODE(port, pin, mode) do {                         \
    (port)->MODER &= ~(3UL << ((pin) * 2));                         \
    (port)->MODER |=  ((mode) << ((pin) * 2));                      \
} while(0)

/* Set alternate function */
#define GPIO_SET_AF(port, pin, af) do {                             \
    uint32_t _reg = (pin) >> 3;                                     \
    uint32_t _bit = ((pin) & 7) * 4;                                \
    (port)->AFR[_reg] &= ~(0xFUL << _bit);                          \
    (port)->AFR[_reg] |=  ((af)  << _bit);                          \
} while(0)

/* ============================================================
 * USART
 * ============================================================ */
#define USART1_BASE     0x40011000UL
#define USART2_BASE     0x40004400UL
#define USART3_BASE     0x40004800UL

typedef struct {
    volatile uint32_t SR;
    volatile uint32_t DR;
    volatile uint32_t BRR;
    volatile uint32_t CR1;
    volatile uint32_t CR2;
    volatile uint32_t CR3;
    volatile uint32_t GTPR;
} USART_Type;

#define USART1          ((USART_Type *) USART1_BASE)
#define USART2          ((USART_Type *) USART2_BASE)
#define USART3          ((USART_Type *) USART3_BASE)

/* USART_SR bits */
#define USART_SR_PE     (1UL << 0)
#define USART_SR_FE     (1UL << 1)
#define USART_SR_NF     (1UL << 2)
#define USART_SR_ORE    (1UL << 3)
#define USART_SR_IDLE   (1UL << 4)
#define USART_SR_RXNE   (1UL << 5)
#define USART_SR_TC     (1UL << 6)
#define USART_SR_TXE    (1UL << 7)

/* USART_CR1 bits */
#define USART_CR1_SBK   (1UL << 0)
#define USART_CR1_RE    (1UL << 2)
#define USART_CR1_TE    (1UL << 3)
#define USART_CR1_IDLEIE (1UL << 4)
#define USART_CR1_RXNEIE (1UL << 5)
#define USART_CR1_TCIE  (1UL << 6)
#define USART_CR1_TXEIE (1UL << 7)
#define USART_CR1_PCE   (1UL << 10)
#define USART_CR1_M     (1UL << 12)
#define USART_CR1_UE    (1UL << 13)

/* ============================================================
 * SPI
 * ============================================================ */
#define SPI1_BASE       0x40013000UL
#define SPI2_BASE       0x40003800UL

typedef struct {
    volatile uint32_t CR1;
    volatile uint32_t CR2;
    volatile uint32_t SR;
    volatile uint32_t DR;
    volatile uint32_t CRCPR;
    volatile uint32_t RXCRCR;
    volatile uint32_t TXCRCR;
    volatile uint32_t I2SCFGR;
    volatile uint32_t I2SPR;
} SPI_Type;

#define SPI1            ((SPI_Type *) SPI1_BASE)
#define SPI2            ((SPI_Type *) SPI2_BASE)

/* SPI_CR1 bits */
#define SPI_CR1_CPHA    (1UL << 0)
#define SPI_CR1_CPOL    (1UL << 1)
#define SPI_CR1_MSTR    (1UL << 2)
#define SPI_CR1_BR_DIV2   (0x0UL << 3)
#define SPI_CR1_BR_DIV4   (0x1UL << 3)
#define SPI_CR1_BR_DIV8   (0x2UL << 3)
#define SPI_CR1_BR_DIV16  (0x3UL << 3)
#define SPI_CR1_BR_DIV32  (0x4UL << 3)
#define SPI_CR1_BR_DIV64  (0x5UL << 3)
#define SPI_CR1_BR_DIV128 (0x6UL << 3)
#define SPI_CR1_BR_DIV256 (0x7UL << 3)
#define SPI_CR1_BR_MASK   (0x7UL << 3)
#define SPI_CR1_SPE     (1UL << 6)
#define SPI_CR1_LSBFIRST (1UL << 7)
#define SPI_CR1_SSI     (1UL << 8)
#define SPI_CR1_SSM     (1UL << 9)
#define SPI_CR1_RXONLY  (1UL << 10)
#define SPI_CR1_DFF     (1UL << 11)
#define SPI_CR1_BIDIOE  (1UL << 14)
#define SPI_CR1_BIDIMODE (1UL << 15)

/* SPI_SR bits */
#define SPI_SR_RXNE     (1UL << 0)
#define SPI_SR_TXE      (1UL << 1)
#define SPI_SR_BSY      (1UL << 7)

/* ============================================================
 * I2C
 * ============================================================ */
#define I2C1_BASE       0x40005400UL
#define I2C2_BASE       0x40005800UL

typedef struct {
    volatile uint32_t CR1;
    volatile uint32_t CR2;
    volatile uint32_t OAR1;
    volatile uint32_t OAR2;
    volatile uint32_t DR;
    volatile uint32_t SR1;
    volatile uint32_t SR2;
    volatile uint32_t CCR;
    volatile uint32_t TRISE;
    volatile uint32_t FLTR;
} I2C_Type;

#define I2C1            ((I2C_Type *) I2C1_BASE)
#define I2C2            ((I2C_Type *) I2C2_BASE)

/* I2C_CR1 bits */
#define I2C_CR1_PE      (1UL << 0)
#define I2C_CR1_SMBUS   (1UL << 1)
#define I2C_CR1_START   (1UL << 8)
#define I2C_CR1_STOP    (1UL << 9)
#define I2C_CR1_ACK     (1UL << 10)
#define I2C_CR1_SWRST   (1UL << 15)

/* I2C_SR1 bits */
#define I2C_SR1_SB      (1UL << 0)
#define I2C_SR1_ADDR    (1UL << 1)
#define I2C_SR1_BTF     (1UL << 2)
#define I2C_SR1_RXNE    (1UL << 6)
#define I2C_SR1_TXE     (1UL << 7)
#define I2C_SR1_BERR    (1UL << 8)
#define I2C_SR1_ARLO    (1UL << 9)
#define I2C_SR1_AF      (1UL << 10)
#define I2C_SR1_OVR     (1UL << 11)
#define I2C_SR1_TIMEOUT (1UL << 14)

/* I2C_SR2 bits */
#define I2C_SR2_BUSY    (1UL << 1)

/* ============================================================
 * TIMERs
 * ============================================================ */
#define TIM2_BASE       0x40000000UL
#define TIM3_BASE       0x40000400UL
#define TIM4_BASE       0x40000800UL

typedef struct {
    volatile uint32_t CR1;
    volatile uint32_t CR2;
    volatile uint32_t SMCR;
    volatile uint32_t DIER;
    volatile uint32_t SR;
    volatile uint32_t EGR;
    volatile uint32_t CCMR1;
    volatile uint32_t CCMR2;
    volatile uint32_t CCER;
    volatile uint32_t CNT;
    volatile uint32_t PSC;
    volatile uint32_t ARR;
    volatile uint32_t RCR;
    volatile uint32_t CCR1;
    volatile uint32_t CCR2;
    volatile uint32_t CCR3;
    volatile uint32_t CCR4;
    volatile uint32_t BDTR;
    volatile uint32_t DCR;
    volatile uint32_t DMAR;
    volatile uint32_t OR;
} TIM_Type;

#define TIM2            ((TIM_Type *) TIM2_BASE)
#define TIM3            ((TIM_Type *) TIM3_BASE)
#define TIM4            ((TIM_Type *) TIM4_BASE)

#define TIM_CR1_CEN     (1UL << 0)
#define TIM_CR1_OPM     (1UL << 3)
#define TIM_CR1_ARPE    (1UL << 7)
#define TIM_DIER_UIE    (1UL << 0)
#define TIM_SR_UIF      (1UL << 0)
#define TIM_EGR_UG      (1UL << 0)

/* ============================================================
 * IWDG (Independent Watchdog)
 * ============================================================ */
#define IWDG_BASE       0x40003000UL
typedef struct {
    volatile uint32_t KR;
    volatile uint32_t PR;
    volatile uint32_t RLR;
    volatile uint32_t SR;
} IWDG_Type;
#define IWDG            ((IWDG_Type *) IWDG_BASE)
#define IWDG_KEY_ENABLE     0xCCCC
#define IWDG_KEY_WRITE      0x5555
#define IWDG_KEY_RELOAD     0xAAAA
#define IWDG_PR_DIV32       3   /* 32kHz/32 = 1kHz */

/* ============================================================
 * ENABLE/DISABLE INTERRUPTS
 * ============================================================ */
#define SNX_ENABLE_IRQ()   __asm volatile("cpsie i" ::: "memory")
#define SNX_DISABLE_IRQ()  __asm volatile("cpsid i" ::: "memory")
#define SNX_DSB()          __asm volatile("dsb" ::: "memory")
#define SNX_ISB()          __asm volatile("isb" ::: "memory")
#define SNX_NOP()          __asm volatile("nop")
#define SNX_WFI()          __asm volatile("wfi" ::: "memory")

/* ============================================================
 * MEMORY MAP
 * ============================================================ */
#define FLASH_ORIGIN    0x08000000UL
#define SRAM1_ORIGIN    0x20000000UL    /* 112 KB */
#define SRAM2_ORIGIN    0x2001C000UL    /* 16 KB  */
#define CCM_ORIGIN      0x10000000UL    /* 64 KB CCM SRAM */

#endif /* STM32F405_REGS_H */
