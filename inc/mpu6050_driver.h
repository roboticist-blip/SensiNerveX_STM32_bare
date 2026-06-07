/**
 * @file    mpu6050_driver.h
 */
#ifndef MPU6050_DRIVER_H
#define MPU6050_DRIVER_H
#include <stdint.h>

typedef enum { MPU_OK=0, MPU_ERR_COMM, MPU_ERR_NOTFOUND, MPU_ERR_SELFTEST } MPU_Status_t;

typedef struct {
    int16_t ax, ay, az;    /* raw ADC counts */
    int16_t gx, gy, gz;
    int16_t temp;
} MPU_RawData_t;

typedef struct {
    float ax_g, ay_g, az_g;      /* acceleration in g */
    float gx_dps, gy_dps, gz_dps; /* angular rate in °/s */
    float temp_c;                 /* temperature in °C */
} MPU_SIData_t;

MPU_Status_t MPU6050_Init(void);
MPU_Status_t MPU6050_Read_Raw(MPU_RawData_t *raw);
MPU_Status_t MPU6050_Read_Calibrated(MPU_RawData_t *raw);
MPU_Status_t MPU6050_Calibrate(uint16_t num_samples);
MPU_Status_t MPU6050_SelfTest(void);
void         MPU6050_Convert(const MPU_RawData_t *raw, MPU_SIData_t *si);

#endif
