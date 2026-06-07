/**
 * @file    system_init.c
 * @brief   STM32F405 system initialisation – 168 MHz, PLL from HSE 8 MHz
 *
 * Called from Reset_Handler before main().
 * Also provides SysTick-based millisecond tick, DWT cycle counter,
 * GPIO configuration, and the IWDG watchdog.
 *
 * Clock tree:
 *   HSI (16 MHz internal)
 *   → PLL: M=8, N=168, P=2 → SYSCLK = 168 MHz
 *   → AHB DIV1   → HCLK  = 168 MHz
 *   → APB1 DIV4  → PCLK1 = 42  MHz (I2C1, USART2, USART3, TIM2-7)
 *   → APB2 DIV2  → PCLK2 = 84  MHz (SPI1, USART1)
 *   → PLL Q=7    → 48 MHz USB OTG (optional)
 *
 * Flash latency: 5 wait states required at 168 MHz (Vdd=3.3V)
 * Voltage scaling: Scale 1 (VOS=1) required for 168 MHz
 */

#include "stm32f405_regs.h"
#include "snx_config.h"
#include "system_init.h"
#include "uart_driver.h"

/* ============================================================
 * Globals
 * ============================================================ */
static volatile uint32_t g_systick_ms = 0;
static volatile uint32_t g_systick_overflow = 0;

/* ============================================================
 * SystemInit – called from startup assembly BEFORE main()
 * Must NOT use global variables (not yet initialised)
 * ============================================================ */
void SystemInit(void)
{
    /* 1. Enable PWR clock and set voltage scaling to Scale 1 */
    RCC->APB1ENR |= RCC_APB1ENR_PWREN;
    (void)RCC->APB1ENR;                     /* Bus sync read                  */
    PWR->CR |= PWR_CR_VOS;                  /* VOS=1 → Scale 1 for 168 MHz    */

    /* 2. Flash: 5 wait states, instruction cache, data cache, prefetch */
    FLASH->ACR = FLASH_ACR_LATENCY_5WS |
                 FLASH_ACR_PRFTEN     |
                 FLASH_ACR_ICEN       |
                 FLASH_ACR_DCEN;

    /* Wait until flash latency is accepted */
    while ((FLASH->ACR & 0x7UL) != 5UL) {}

    /* 3. Use HSI for PLL so boot does not depend on board HSE value.
     * Some STM32F405 boards use 8 MHz HSE, others use 25 MHz. An HSE
     * mismatch can make PLL lock fail before UART is available.
     */
    RCC->CR |= RCC_CR_HSION;
    uint32_t timeout = 0x50000;
    while (!(RCC->CR & RCC_CR_HSIRDY) && --timeout) {}
    if (!timeout) {
        while (1) { SNX_NOP(); }
    }

    /* PLL from HSI: M=8, N=168, P=2 → 168 MHz from 16 MHz HSI */
    RCC->PLLCFGR = (8UL   <<  0) |  /* PLLM = 8                        */
                   (168UL <<  6) |  /* PLLN = 168                       */
                   (0UL   << 16) |  /* PLLP = /2                        */
                   (0UL   << 22) |  /* PLL SRC = HSI                    */
                   (7UL   << 24);   /* PLLQ = 7                         */

    /* 4. Enable PLL */
    RCC->CR |= RCC_CR_PLLON;
    timeout = 0x50000;
    while (!(RCC->CR & RCC_CR_PLLRDY) && --timeout) {}
    if (!timeout) {
        while (1) { SNX_NOP(); }
    }

    /* 5. Configure bus prescalers BEFORE switching clock source */
    /* AHB=/1, APB1=/4, APB2=/2 */
    RCC->CFGR = (0UL  << 4)  |   /* HPRE:  AHB DIV1       (0000)           */
                (5UL  << 10) |   /* PPRE1: APB1 DIV4      (101)            */
                (4UL  << 13);    /* PPRE2: APB2 DIV2      (100)            */

    /* 6. Switch SYSCLK to PLL */
    RCC->CFGR |= RCC_CFGR_SW_PLL;
    timeout = 0x50000;
    while (((RCC->CFGR & RCC_CFGR_SWS_MASK) != RCC_CFGR_SWS_PLL) && --timeout) {}
    if (!timeout) {
        while (1) { SNX_NOP(); }
    }

    /* 7. Enable FPU (CPACR already done in startup.s, belt+suspenders) */
    SCB->CPACR |= (0xFUL << 20);
    __asm volatile("dsb");
    __asm volatile("isb");
}

/* ============================================================
 * SysTick init: 1 ms tick @ 168 MHz
 * ============================================================ */
void SysTick_Init(void)
{
    /* Reload = HCLK / 1000 - 1 = 167999 */
    SYSTICK->LOAD = (SNX_HCLK_HZ / 1000UL) - 1UL;
    SYSTICK->VAL  = 0UL;
    SYSTICK->CTRL = SYSTICK_CTRL_CLKSOURCE |   /* processor clock            */
                    SYSTICK_CTRL_TICKINT    |   /* exception on underflow     */
                    SYSTICK_CTRL_ENABLE;
}

/* ============================================================
 * DWT cycle counter init (for sub-ms timing)
 * ============================================================ */
void DWT_Init(void)
{
    CoreDebug_DEMCR |= CoreDebug_DEMCR_TRCENA;
    DWT->CYCCNT     = 0;
    DWT->CTRL      |= DWT_CTRL_CYCCNTENA;
}

/* SysTick ISR */
void SysTick_Handler(void)
{
    g_systick_ms++;
}

uint32_t millis(void)
{
    return g_systick_ms;
}

void delay_ms(uint32_t ms)
{
    uint32_t start = g_systick_ms;
    while ((g_systick_ms - start) < ms) {
        SNX_NOP();
    }
}

/* Microsecond delay using DWT */
void delay_us(uint32_t us)
{
    uint32_t start = DWT->CYCCNT;
    uint32_t ticks = us * (SNX_HCLK_HZ / 1000000UL);
    while ((DWT->CYCCNT - start) < ticks) {
        SNX_NOP();
    }
}

/* DWT microsecond timestamp */
uint32_t micros(void)
{
    return DWT->CYCCNT / (SNX_HCLK_HZ / 1000000UL);
}

/* ============================================================
 * GPIO Peripheral Clock Enable + Pin Config
 * ============================================================ */
void GPIO_Init_All(void)
{
    /* Enable all GPIO clocks */
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN |
                    RCC_AHB1ENR_GPIOBEN |
                    RCC_AHB1ENR_GPIOCEN |
                    RCC_AHB1ENR_GPIODEN;
    (void)RCC->AHB1ENR;   /* sync */

    /* ---- LED: PC13 (Blue LED, Active LOW on WeAct board) ---- */
    GPIO_SET_MODE(GPIOC, 13, GPIO_MODE_OUTPUT);
    GPIOC->OTYPER  &= ~(1UL << 13);  /* push-pull */
    GPIOC->OSPEEDR |=  (GPIO_SPEED_LOW << (13*2));
    GPIO_SET(GPIOC, 13);             /* LED OFF (active LOW) */

    /* ---- STATUS LED: PA8 ---- */
    GPIO_SET_MODE(GPIOA, 8, GPIO_MODE_OUTPUT);
    GPIOA->OTYPER  &= ~(1UL << 8);
    GPIOA->OSPEEDR |=  (GPIO_SPEED_LOW << (8*2));
    GPIO_CLR(GPIOA, 8);              /* OFF */

    /* ---- USER BUTTON: PA0 (input with pull-up) ---- */
    GPIO_SET_MODE(GPIOA, 0, GPIO_MODE_INPUT);
    GPIOA->PUPDR   &= ~(3UL << (0*2));
    GPIOA->PUPDR   |=  (GPIO_PUPD_PU << (0*2));

    /* ---- MPU-6050 INT: PB0 (input, no pull – MPU drives it) ---- */
    GPIO_SET_MODE(GPIOB, 0, GPIO_MODE_INPUT);
    GPIOB->PUPDR   &= ~(3UL << (0*2));

    /* ---- USART2: PA2 (TX), PA3 (RX) ---- */
    GPIO_SET_MODE(GPIOA, 2, GPIO_MODE_AF);
    GPIO_SET_MODE(GPIOA, 3, GPIO_MODE_AF);
    GPIO_SET_AF(GPIOA, 2, GPIO_AF7_USART2);
    GPIO_SET_AF(GPIOA, 3, GPIO_AF7_USART2);
    GPIOA->OSPEEDR |= (GPIO_SPEED_FAST << (2*2)) | (GPIO_SPEED_FAST << (3*2));

    /* ---- USART3: PB10 (TX), PB11 (RX) ---- */
    GPIO_SET_MODE(GPIOB, 10, GPIO_MODE_AF);
    GPIO_SET_MODE(GPIOB, 11, GPIO_MODE_AF);
    GPIO_SET_AF(GPIOB, 10, GPIO_AF7_USART3);
    GPIO_SET_AF(GPIOB, 11, GPIO_AF7_USART3);
    GPIOB->OSPEEDR |= (GPIO_SPEED_FAST << (10*2)) | (GPIO_SPEED_FAST << (11*2));

    /* ---- SPI1: PA4 (CS), PA5 (CLK), PA6 (MISO), PA7 (MOSI) ---- */
    /* CS as GPIO output, manually controlled */
    GPIO_SET_MODE(GPIOA, 4, GPIO_MODE_OUTPUT);
    GPIOA->OTYPER  &= ~(1UL << 4);
    GPIOA->OSPEEDR |= (GPIO_SPEED_HIGH << (4*2));
    GPIO_SET(GPIOA, 4);              /* CS HIGH (deselect SD card) */

    /* SPI1 pins as AF5 */
    GPIO_SET_MODE(GPIOA, 5, GPIO_MODE_AF);
    GPIO_SET_MODE(GPIOA, 6, GPIO_MODE_AF);
    GPIO_SET_MODE(GPIOA, 7, GPIO_MODE_AF);
    GPIO_SET_AF(GPIOA, 5, GPIO_AF5_SPI1);
    GPIO_SET_AF(GPIOA, 6, GPIO_AF5_SPI1);
    GPIO_SET_AF(GPIOA, 7, GPIO_AF5_SPI1);
    GPIOA->OSPEEDR |= (GPIO_SPEED_HIGH << (5*2)) |
                      (GPIO_SPEED_HIGH << (6*2)) |
                      (GPIO_SPEED_HIGH << (7*2));
    /* Pull-up on MISO (float protection) */
    GPIOA->PUPDR   |= (GPIO_PUPD_PU << (6*2));

    /* ---- I2C1: PB6 (SCL), PB7 (SDA) – open-drain, no internal pull ---- */
    /* External 4.7kΩ pull-ups required on PCB */
    GPIO_SET_MODE(GPIOB, 6, GPIO_MODE_AF);
    GPIO_SET_MODE(GPIOB, 7, GPIO_MODE_AF);
    GPIO_SET_AF(GPIOB, 6, GPIO_AF4_I2C1);
    GPIO_SET_AF(GPIOB, 7, GPIO_AF4_I2C1);
    GPIOB->OTYPER  |= (1UL << 6) | (1UL << 7);     /* open-drain */
    GPIOB->OSPEEDR &= ~((3UL << (6*2)) | (3UL << (7*2)));
    GPIOB->OSPEEDR |=  (GPIO_SPEED_FAST << (6*2)) |
                       (GPIO_SPEED_FAST << (7*2));
    /* Enable internal pull-ups (strong) as backup */
    GPIOB->PUPDR   |= (GPIO_PUPD_PU << (6*2)) | (GPIO_PUPD_PU << (7*2));
}

/* ============================================================
 * IWDG (Independent Watchdog) ~8 second timeout
 * IWDG uses LSI ~32 kHz oscillator
 * Timeout = 4096 * 2^PR * RL / 32000
 * PR=3 (DIV32): timeout = 4096*32*RL/32000 = 4.096*RL ms
 * RL = 0xFFF (4095): timeout ≈ 16.7 s (maximum)
 * RL = 62:            timeout ≈ 7.93 s (≈ 8 s)
 * ============================================================ */
void IWDG_Init(void)
{
    IWDG->KR  = IWDG_KEY_ENABLE;       /* Start IWDG                         */
    IWDG->KR  = IWDG_KEY_WRITE;        /* Unlock PR and RLR                  */
    IWDG->PR  = IWDG_PR_DIV32;         /* Prescaler DIV32                    */
    IWDG->RLR = 62;                    /* ~7.93 s timeout                    */
    while (IWDG->SR) {}                /* Wait until update complete         */
    IWDG->KR  = IWDG_KEY_RELOAD;       /* Reset counter                      */
}

void IWDG_Feed(void)
{
    IWDG->KR = IWDG_KEY_RELOAD;
}

/* ============================================================
 * LED helpers
 * ============================================================ */
void LED_Blue_On(void)  { GPIO_CLR(GPIOC, 13); }   /* Active LOW */
void LED_Blue_Off(void) { GPIO_SET(GPIOC, 13); }
void LED_Blue_Toggle(void) { GPIO_TOGGLE(GPIOC, 13); }

void LED_Status_On(void)  { GPIO_SET(GPIOA, 8); }
void LED_Status_Off(void) { GPIO_CLR(GPIOA, 8); }
void LED_Status_Toggle(void) { GPIO_TOGGLE(GPIOA, 8); }

/* Short blink: N times, 100ms on/off */
void LED_Blink(uint8_t n)
{
    for (uint8_t i = 0; i < n; i++) {
        LED_Blue_On();
        delay_ms(100);
        LED_Blue_Off();
        delay_ms(100);
    }
}

/* HardFault handler – blink SOS then loop */
void HardFault_Handler(void)
{
    SNX_DISABLE_IRQ();
    while (1) {
        /* SOS in Morse: ... --- ... */
        for (int i = 0; i < 3; i++) { LED_Blue_On(); delay_ms(200); LED_Blue_Off(); delay_ms(200); }
        delay_ms(400);
        for (int i = 0; i < 3; i++) { LED_Blue_On(); delay_ms(600); LED_Blue_Off(); delay_ms(200); }
        delay_ms(400);
        for (int i = 0; i < 3; i++) { LED_Blue_On(); delay_ms(200); LED_Blue_Off(); delay_ms(200); }
        delay_ms(1000);
    }
}
