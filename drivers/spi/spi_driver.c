/**
 * @file    spi_driver.c
 * @brief   SPI1 bare-metal driver for STM32F405 (SD card interface)
 *
 * SPI Mode 0 (CPOL=0, CPHA=0) – required by SD card spec
 * APB2 clock = 84 MHz
 * Init speed: 84/256 ≈ 328 kHz (within 400 kHz SD card init limit)
 * Fast speed: 84/8  = 10.5 MHz (safe for most SD cards)
 *
 * CS is controlled manually (GPIO PA4) – not hardware NSS.
 */

#include "spi_driver.h"
#include "stm32f405_regs.h"
#include "snx_config.h"
#include "system_init.h"

/* CS macros */
#define SD_CS_LOW()     GPIO_CLR(GPIOA, 4)
#define SD_CS_HIGH()    GPIO_SET(GPIOA, 4)

/* ============================================================
 * SPI1 Init
 * ============================================================ */
void SPI1_Init(SPI_Speed_t speed)
{
    RCC->APB2ENR |= RCC_APB2ENR_SPI1EN;
    (void)RCC->APB2ENR;

    /* Disable SPI while configuring */
    SPI1->CR1 = 0;

    uint32_t br_bits;
    switch (speed) {
        case SPI_SPEED_INIT: br_bits = SPI_CR1_BR_DIV256; break;  /* ~328 kHz */
        case SPI_SPEED_SLOW: br_bits = SPI_CR1_BR_DIV64;  break;  /* ~1.3 MHz */
        case SPI_SPEED_FAST: br_bits = SPI_CR1_BR_DIV8;   break;  /* ~10.5 MHz */
        default:             br_bits = SPI_CR1_BR_DIV256; break;
    }

    SPI1->CR1 = br_bits        |   /* Baud rate                             */
                SPI_CR1_MSTR   |   /* Master mode                           */
                SPI_CR1_SSM    |   /* Software NSS management               */
                SPI_CR1_SSI    |   /* NSS internal high (no slave assertion) */
                SPI_CR1_SPE;       /* Enable SPI                            */
    /* CPOL=0, CPHA=0 = Mode 0 (default) */
    SPI1->CR2 = 0;

    SD_CS_HIGH();   /* Deselect SD card */
}

void SPI1_Set_Speed(SPI_Speed_t speed)
{
    /* Must disable SPI to change baudrate */
    SPI1->CR1 &= ~SPI_CR1_SPE;

    SPI1->CR1 &= ~SPI_CR1_BR_MASK;
    switch (speed) {
        case SPI_SPEED_INIT: SPI1->CR1 |= SPI_CR1_BR_DIV256; break;
        case SPI_SPEED_SLOW: SPI1->CR1 |= SPI_CR1_BR_DIV64;  break;
        case SPI_SPEED_FAST: SPI1->CR1 |= SPI_CR1_BR_DIV8;   break;
    }

    SPI1->CR1 |= SPI_CR1_SPE;
}

/* ============================================================
 * Single byte exchange (TX and RX simultaneously)
 * ============================================================ */
uint8_t SPI1_Exchange(uint8_t byte)
{
    while (!(SPI1->SR & SPI_SR_TXE)) {}   /* Wait TX buffer empty */
    SPI1->DR = byte;
    while (!(SPI1->SR & SPI_SR_RXNE)) {}  /* Wait RX data ready   */
    return (uint8_t)SPI1->DR;
}

/* Send 0xFF (idle) and discard response */
void SPI1_Send_Dummy(void)
{
    SPI1_Exchange(0xFF);
}

/* Send N dummy bytes (for SD card timing) */
void SPI1_Dummy_Clocks(uint8_t n)
{
    for (uint8_t i = 0; i < n; i++) SPI1_Exchange(0xFF);
}

/* Multi-byte write */
void SPI1_Write_Buf(const uint8_t *buf, uint16_t len)
{
    for (uint16_t i = 0; i < len; i++) {
        while (!(SPI1->SR & SPI_SR_TXE)) {}
        SPI1->DR = buf[i];
        while (!(SPI1->SR & SPI_SR_RXNE)) {}
        (void)SPI1->DR;  /* discard RX */
    }
    while (SPI1->SR & SPI_SR_BSY) {}
}

/* Multi-byte read (send 0xFF during read) */
void SPI1_Read_Buf(uint8_t *buf, uint16_t len)
{
    for (uint16_t i = 0; i < len; i++) {
        while (!(SPI1->SR & SPI_SR_TXE)) {}
        SPI1->DR = 0xFF;
        while (!(SPI1->SR & SPI_SR_RXNE)) {}
        buf[i] = (uint8_t)SPI1->DR;
    }
}

/* CS control */
void SPI1_CS_Low(void)  { SD_CS_LOW();  }
void SPI1_CS_High(void) { SD_CS_HIGH(); }
