/**
 * @file    i2c_driver.c
 * @brief   I2C1 bare-metal driver for STM32F405
 *
 * Configuration:
 *   - Standard mode: 100 kHz (for MPU-6050 init / single reads)
 *   - Fast mode: 400 kHz (for burst reads of 14 bytes @ 1 kHz)
 *   - 7-bit addressing
 *   - Polling with timeout (no DMA, no interrupts for simplicity)
 *
 * APB1 clock: 42 MHz (PCLK1)
 *
 * Fast mode CCR calculation:
 *   T_high = T_low = T_scl/2
 *   CCR = PCLK1 / (2 * f_scl)
 *       = 42,000,000 / (2 * 400,000) = 52.5 → 53
 *   TRISE = floor(PCLK1 * 300ns) + 1  [300ns = max rise time fast mode]
 *         = floor(42 * 0.3) + 1 = 12 + 1 = 13
 */

#include "i2c_driver.h"
#include "stm32f405_regs.h"
#include "snx_config.h"
#include "system_init.h"

#define I2C_TIMEOUT_MS      10
#define I2C_BUSY_TIMEOUT    1000000UL

/* ============================================================
 * I2C bus recovery (if SDA stuck low)
 * SET ODR HIGH FIRST before switching to output, so open-drain
 * pins are released (not driven low) on mode switch.
 * ============================================================ */
static void i2c_bus_recover(void)
{
    /* Pre-set ODR high for PB6 and PB7 BEFORE switching to output.
     * This ensures open-drain output = released = pulled high by pullups.
     * Without this, ODR=0 (reset value) drives SDA low on mode switch,
     * creating a spurious START and confusing any slave on the bus. */
    GPIOB->BSRR = (1UL << 6) | (1UL << 7);   /* Set PB6, PB7 HIGH in ODR */

    /* Switch PB6 (SCL) and PB7 (SDA) to GPIO output, open-drain */
    GPIOB->MODER &= ~((3UL << 12) | (3UL << 14));
    GPIOB->MODER |=  ((1UL << 12) | (1UL << 14));
    GPIOB->OTYPER |= (1UL << 6) | (1UL << 7);
    delay_us(10);

    /* Clock SCL 9 times while SDA is released (high) */
    for (int i = 0; i < 9; i++) {
        GPIO_CLR(GPIOB, 6); delay_us(5);   /* SCL low  */
        GPIO_SET(GPIOB, 6); delay_us(5);   /* SCL high */
        /* If SDA is released by slave, stop early */
        if (GPIOB->IDR & (1UL << 7)) { /* SDA is high */ }
    }

    /* Generate STOP: SDA low while SCL high, then SDA high */
    GPIO_CLR(GPIOB, 7); delay_us(5);   /* SDA low  */
    GPIO_SET(GPIOB, 6); delay_us(5);   /* SCL high */
    GPIO_SET(GPIOB, 7); delay_us(5);   /* SDA high -> STOP */
    delay_us(10);

    /* Restore PB6/PB7 to AF mode (I2C1) */
    GPIOB->MODER &= ~((3UL << 12) | (3UL << 14));
    GPIOB->MODER |=  ((2UL << 12) | (2UL << 14));
    delay_us(10);
}

/* ============================================================
 * I2C1 Init — STM32F4 errata 2.14.4 compliant sequence
 * ============================================================ */
void I2C1_Init(I2C_Speed_t speed)
{
    /* 1. Enable I2C1 peripheral clock */
    RCC->APB1ENR |= RCC_APB1ENR_I2C1EN;
    (void)RCC->APB1ENR;   /* bus sync */

    /* 2. Disable peripheral (PE=0) — required before writing CCR/TRISE */
    I2C1->CR1 = 0;
    delay_us(10);

    /* 3. Configure timing with PE=0 */
    I2C1->CR2 = 42;   /* FREQ = PCLK1 in MHz */

    if (speed == I2C_SPEED_STANDARD) {
        I2C1->CCR   = 210;   /* 100 kHz: PCLK1/(2*100k) = 42M/200k */
        I2C1->TRISE = 43;    /* 1000ns * 42MHz + 1 */
    } else {
        I2C1->CCR   = (1UL << 15) | 35;  /* 400 kHz fast, DUTY=0 */
        I2C1->TRISE = 14;                 /* 300ns * 42MHz + 1 */
    }

    /* 4. Enable peripheral */
    I2C1->CR1 = I2C_CR1_PE | I2C_CR1_ACK;
    delay_us(10);

    /* 5. Errata 2.14.4: if BUSY stuck after PE=1, SWRST with PE alive */
    if (I2C1->SR2 & I2C_SR2_BUSY) {
        I2C1->CR1 |= I2C_CR1_SWRST;
        delay_us(10);
        I2C1->CR1 &= ~I2C_CR1_SWRST;
        delay_us(10);
        /* Reconfigure — SWRST clears PE and CR2 */
        I2C1->CR2 = 42;
        if (speed == I2C_SPEED_STANDARD) {
            I2C1->CCR   = 210;
            I2C1->TRISE = 43;
        } else {
            I2C1->CCR   = (1UL << 15) | 35;
            I2C1->TRISE = 14;
        }
        I2C1->CR1 = I2C_CR1_PE | I2C_CR1_ACK;
        delay_us(10);
    }

    /* 6. If BUSY still stuck, the slave is holding SDA low.
     *    Physical bus recovery: 9 SCL clocks + STOP, then re-enable. */
    if (I2C1->SR2 & I2C_SR2_BUSY) {
        I2C1->CR1 = 0;   /* PE=0 before touching pins */
        delay_us(10);
        i2c_bus_recover();
        /* Re-init peripheral after physical recovery */
        I2C1->CR2 = 42;
        if (speed == I2C_SPEED_STANDARD) {
            I2C1->CCR   = 210;
            I2C1->TRISE = 43;
        } else {
            I2C1->CCR   = (1UL << 15) | 35;
            I2C1->TRISE = 14;
        }
        I2C1->CR1 = I2C_CR1_PE | I2C_CR1_ACK;
        delay_us(10);
    }
}

/* ============================================================
 * Internal helpers
 * ============================================================ */
static I2C_Status_t i2c_wait_flag(volatile uint32_t *reg,
                                   uint32_t flag,
                                   uint32_t timeout_us)
{
    uint32_t start = DWT->CYCCNT;
    uint32_t ticks = timeout_us * (SNX_HCLK_HZ / 1000000UL);
    while (!(*reg & flag)) {
        if ((DWT->CYCCNT - start) > ticks) return I2C_ERR_TIMEOUT;
        if (I2C1->SR1 & (I2C_SR1_BERR | I2C_SR1_ARLO | I2C_SR1_AF)) {
            I2C1->SR1 = 0;
            return I2C_ERR_BUS;
        }
    }
    return I2C_OK;
}

static I2C_Status_t i2c_start(uint8_t repeated)
{
    if(!repeated)
    {
        uint32_t t = I2C_BUSY_TIMEOUT;

        while ((I2C1->SR2 & I2C_SR2_BUSY) && --t) {}

        if(!t)
        {
            i2c_bus_recover();
            return I2C_ERR_BUSY;
        }
    }

    I2C1->CR1 |= I2C_CR1_START;

    return i2c_wait_flag(
            &I2C1->SR1,
            I2C_SR1_SB,
            5000);
}

static I2C_Status_t i2c_restart(void)
{
    I2C1->CR1 |= I2C_CR1_START;

    return i2c_wait_flag(
        &I2C1->SR1,
        I2C_SR1_SB,
        5000);
}

static I2C_Status_t i2c_send_addr(uint8_t addr, uint8_t rw)
{
    I2C1->DR = (addr << 1) | rw;
    I2C_Status_t r = i2c_wait_flag(&I2C1->SR1, I2C_SR1_ADDR, 5000);
    if (r != I2C_OK) return r;
    (void)I2C1->SR1;
    (void)I2C1->SR2;    /* Clears ADDR flag */
    return I2C_OK;
}

static void i2c_stop(void)
{
    I2C1->CR1 |= I2C_CR1_STOP;
    /* Brief delay to let STOP condition complete */
    uint32_t t = 50000;
    while ((I2C1->CR1 & I2C_CR1_STOP) && --t) {}
}

/* ============================================================
 * Write N bytes to device
 * ============================================================ */
I2C_Status_t I2C1_Write(uint8_t dev_addr, const uint8_t *data, uint8_t len)
{
    I2C_Status_t r;

    r = i2c_start(0);
    if (r != I2C_OK) { i2c_stop(); return r; }

    r = i2c_send_addr(dev_addr, 0);   /* Write: rw=0 */
    if (r != I2C_OK) { i2c_stop(); return r; }

    for (uint8_t i = 0; i < len; i++) {
        r = i2c_wait_flag(&I2C1->SR1, I2C_SR1_TXE, 5000);
        if (r != I2C_OK) { i2c_stop(); return r; }
        I2C1->DR = data[i];
    }
    r = i2c_wait_flag(&I2C1->SR1, I2C_SR1_BTF, 5000);
    i2c_stop();
    return r;
}

/* Write register: [reg_addr, value] */
I2C_Status_t I2C1_Write_Reg(uint8_t dev_addr, uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = { reg, val };
    return I2C1_Write(dev_addr, buf, 2);
}

/* ============================================================
 * Read N bytes from device (with restart)
 * ============================================================ */
I2C_Status_t I2C1_Read(uint8_t dev_addr, uint8_t reg, uint8_t *data, uint8_t len)
{
    I2C_Status_t r;

    /* Write register address */
    r = i2c_start(1);
    if (r != I2C_OK) { i2c_stop(); return r; }
    r = i2c_send_addr(dev_addr, 0);
    if (r != I2C_OK) { i2c_stop(); return r; }
    r = i2c_wait_flag(&I2C1->SR1, I2C_SR1_TXE, 5000);
    if (r != I2C_OK) { i2c_stop(); return r; }
    I2C1->DR = reg;
    r = i2c_wait_flag(&I2C1->SR1, I2C_SR1_BTF, 5000);
    if (r != I2C_OK) { i2c_stop(); return r; }

    /* Repeated START for read */
    r = i2c_start(1);
    if (r != I2C_OK) { i2c_stop(); return r; }
    r = i2c_send_addr(dev_addr, 1);   /* Read: rw=1 */
    if (r != I2C_OK) { i2c_stop(); return r; }

    /* Read bytes (NACK on last byte, STOP after) */
    for (uint8_t i = 0; i < len; i++) {
        if (i == len - 1) {
            /* Disable ACK for last byte */
            I2C1->CR1 &= ~I2C_CR1_ACK;
            /* Program STOP before reading last byte */
            I2C1->CR1 |= I2C_CR1_STOP;
        }
        r = i2c_wait_flag(&I2C1->SR1, I2C_SR1_RXNE, 5000);
        if (r != I2C_OK) return r;
        data[i] = (uint8_t)I2C1->DR;
    }

    /* Re-enable ACK for next transaction */
    I2C1->CR1 |= I2C_CR1_ACK;
    return I2C_OK;
}

/* Read single register */
I2C_Status_t I2C1_Read_Reg(uint8_t dev_addr, uint8_t reg, uint8_t *val)
{
    return I2C1_Read(dev_addr, reg, val, 1);
}
