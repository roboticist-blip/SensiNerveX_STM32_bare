/**
 * @file    i2c_driver.h
 */
#ifndef I2C_DRIVER_H
#define I2C_DRIVER_H
#include <stdint.h>

typedef enum { I2C_OK=0, I2C_ERR_TIMEOUT, I2C_ERR_BUS, I2C_ERR_BUSY } I2C_Status_t;
typedef enum { I2C_SPEED_STANDARD=0, I2C_SPEED_FAST=1 } I2C_Speed_t;

void         I2C1_Init(I2C_Speed_t speed);
I2C_Status_t I2C1_Write(uint8_t dev_addr, const uint8_t *data, uint8_t len);
I2C_Status_t I2C1_Write_Reg(uint8_t dev_addr, uint8_t reg, uint8_t val);
I2C_Status_t I2C1_Read(uint8_t dev_addr, uint8_t reg, uint8_t *data, uint8_t len);
I2C_Status_t I2C1_Read_Reg(uint8_t dev_addr, uint8_t reg, uint8_t *val);

#endif
