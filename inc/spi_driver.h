/**
 * @file    spi_driver.h
 */
#ifndef SPI_DRIVER_H
#define SPI_DRIVER_H
#include <stdint.h>

typedef enum { SPI_SPEED_INIT=0, SPI_SPEED_SLOW, SPI_SPEED_FAST } SPI_Speed_t;

void    SPI1_Init(SPI_Speed_t speed);
void    SPI1_Set_Speed(SPI_Speed_t speed);
uint8_t SPI1_Exchange(uint8_t byte);
void    SPI1_Send_Dummy(void);
void    SPI1_Dummy_Clocks(uint8_t n);
void    SPI1_Write_Buf(const uint8_t *buf, uint16_t len);
void    SPI1_Read_Buf(uint8_t *buf, uint16_t len);
void    SPI1_CS_Low(void);
void    SPI1_CS_High(void);

#endif
