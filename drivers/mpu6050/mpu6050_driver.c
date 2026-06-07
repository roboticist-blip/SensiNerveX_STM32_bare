/**
 * @file    mpu6050_driver.c
 * @brief   MPU-6050 IMU driver – SensiNerveX v2.0
 *
 * Features:
 *   - Full register-level initialisation
 *   - 1 kHz sampling via TIM2 interrupt trigger
 *   - 14-byte burst read (accel + temp + gyro) via I2C1 fast mode
 *   - Runtime calibration (static offset estimation over 512 samples)
 *   - Raw data in hardware units + converted to SI units (g, °/s, °C)
 *   - DMP disabled (we do our own feature extraction)
 *   - FIFO disabled (DMA not needed; 14 bytes at 1kHz is fine on 168MHz)
 *
 * MPU-6050 Register Map (selected):
 *   0x6B  PWR_MGMT_1      – reset, sleep, clock select
 *   0x6C  PWR_MGMT_2      – axis disable
 *   0x19  SMPLRT_DIV      – sample rate divider
 *   0x1A  CONFIG          – DLPF, FSYNC
 *   0x1B  GYRO_CONFIG     – full scale range
 *   0x1C  ACCEL_CONFIG    – full scale range
 *   0x38  INT_ENABLE       – interrupt enable
 *   0x3A  INT_STATUS       – interrupt status
 *   0x3B  ACCEL_XOUT_H    – data registers (14 bytes total)
 *   0x75  WHO_AM_I        – device ID (should read 0x68)
 */

#include "mpu6050_driver.h"
#include "i2c_driver.h"
#include "stm32f405_regs.h"
#include "snx_config.h"
#include "system_init.h"
#include "uart_driver.h"
#include <string.h>

/* ============================================================
 * MPU-6050 Register addresses
 * ============================================================ */
#define MPU_REG_SELF_TEST_X     0x0D
#define MPU_REG_SELF_TEST_Y     0x0E
#define MPU_REG_SELF_TEST_Z     0x0F
#define MPU_REG_SELF_TEST_A     0x10
#define MPU_REG_SMPLRT_DIV      0x19
#define MPU_REG_CONFIG          0x1A
#define MPU_REG_GYRO_CONFIG     0x1B
#define MPU_REG_ACCEL_CONFIG    0x1C
#define MPU_REG_FIFO_EN         0x23
#define MPU_REG_INT_PIN_CFG     0x37
#define MPU_REG_INT_ENABLE      0x38
#define MPU_REG_INT_STATUS      0x3A
#define MPU_REG_ACCEL_XOUT_H    0x3B    /* 14 bytes: AX,AY,AZ,TEMP,GX,GY,GZ */
#define MPU_REG_TEMP_OUT_H      0x41
#define MPU_REG_GYRO_XOUT_H     0x43
#define MPU_REG_USER_CTRL       0x6A
#define MPU_REG_PWR_MGMT_1      0x6B
#define MPU_REG_PWR_MGMT_2      0x6C
#define MPU_REG_FIFO_COUNTH     0x72
#define MPU_REG_FIFO_R_W        0x74
#define MPU_REG_WHO_AM_I        0x75

#define MPU_WHO_AM_I_VAL        0x68    /* expected response                  */

/* ============================================================
 * Calibration offsets (computed at runtime)
 * ============================================================ */
static struct {
    int16_t ax, ay, az;
    int16_t gx, gy, gz;
    int16_t temp;
    int     calibrated;
} g_mpu_cal = {0};

/* ============================================================
 * MPU6050_Init
 * ============================================================ */
MPU_Status_t MPU6050_Init(void)
{
    uint8_t who = 0;
    delay_ms(100);    /* MPU power-on time */

    I2C1_Init(I2C_SPEED_STANDARD);    /* Re-init at standard speed for first contact */
 /*    I2C1_Init(I2C_SPEED_STANDARD);

    /* === DIAGNOSTIC: print I2C state and scan bus === */
 /*    snx_printf("[I2C-DBG] CR1=0x%04X  CR2=0x%04X  SR2=0x%04X\r\n",
               I2C1->CR1, I2C1->CR2, I2C1->SR2);
    snx_println("[I2C-DBG] Scanning bus 0x08-0x77...");
    for (uint8_t addr = 0x08; addr <= 0x77; addr++) {
        I2C1->CR1 |= I2C_CR1_START | I2C_CR1_ACK;
        uint32_t t = 200000;
        while (!(I2C1->SR1 & I2C_SR1_SB) && --t) {}
        if (!t) {
            snx_printf("[I2C-DBG] 0x%02X: START TIMEOUT SR1=0x%04X SR2=0x%04X\r\n",
                       addr, I2C1->SR1, I2C1->SR2);
            break;
        }
        I2C1->DR = (uint8_t)(addr << 1);
        t = 200000;
        while (!(I2C1->SR1 & (I2C_SR1_ADDR | I2C_SR1_AF)) && --t) {}
        if (I2C1->SR1 & I2C_SR1_ADDR) {
            (void)I2C1->SR1; (void)I2C1->SR2;
            snx_printf("[I2C-DBG] 0x%02X: ACK  <-- FOUND\r\n", addr);
        } else {
            I2C1->SR1 = 0;
        }
        I2C1->CR1 |= I2C_CR1_STOP;
        delay_us(200);
    }
    snx_println("[I2C-DBG] Scan complete."); */

    /* 2. Reset device */
    I2C1_Write_Reg(MPU6050_I2C_ADDR, MPU_REG_PWR_MGMT_1, 0x80);  /* DEVICE_RESET */
    delay_ms(100);

    /* 3. Wake up, use PLL with X-axis gyro as clock (more stable than internal 8MHz) */
    I2C1_Write_Reg(MPU6050_I2C_ADDR, MPU_REG_PWR_MGMT_1, 0x01);  /* CLKSEL=1 */
    delay_ms(10);

    /* 4. Sample rate divider
     * SAMPLE_RATE = GYRO_OUTPUT_RATE / (1 + SMPLRT_DIV)
     * GYRO_OUTPUT_RATE = 1000 Hz when DLPF enabled
     * SMPLRT_DIV = 1000/TARGET_HZ - 1 = 1000/1000 - 1 = 0  → 1000 Hz */
    I2C1_Write_Reg(MPU6050_I2C_ADDR, MPU_REG_SMPLRT_DIV, 0x00);  /* 1000 Hz */

    /* 5. DLPF: 184 Hz BW (smooth but still fast enough for vibration) */
    I2C1_Write_Reg(MPU6050_I2C_ADDR, MPU_REG_CONFIG, MPU6050_DLPF_CFG);

    /* 6. Gyro full scale: ±250 °/s */
    I2C1_Write_Reg(MPU6050_I2C_ADDR, MPU_REG_GYRO_CONFIG,
                   (MPU6050_GYRO_FS << 3));

    /* 7. Accel full scale: ±2g */
    I2C1_Write_Reg(MPU6050_I2C_ADDR, MPU_REG_ACCEL_CONFIG,
                   (MPU6050_ACCEL_FS << 3));

    /* 8. Disable FIFO (we poll manually via TIM2 ISR) */
    I2C1_Write_Reg(MPU6050_I2C_ADDR, MPU_REG_FIFO_EN, 0x00);

    /* 9. INT pin: active high, push-pull, latch until read, cleared by read */
    I2C1_Write_Reg(MPU6050_I2C_ADDR, MPU_REG_INT_PIN_CFG, 0x30);

    /* 10. Enable DATA_RDY interrupt on INT pin */
    I2C1_Write_Reg(MPU6050_I2C_ADDR, MPU_REG_INT_ENABLE, 0x01);

    /* 11. Enable all axes on both gyro and accel */
    I2C1_Write_Reg(MPU6050_I2C_ADDR, MPU_REG_PWR_MGMT_2, 0x00);

        I2C_Status_t ir;

ir = I2C1_Read_Reg(
        MPU6050_I2C_ADDR,
        MPU_REG_WHO_AM_I,
        &who);

if(ir != I2C_OK)
{
    snx_printf(
        "[I2C-FAIL] r=%d "
        "SR1=0x%04X "
        "SR2=0x%04X "
        "CR1=0x%04X "
        "DR=0x%02X\r\n",
        ir,
        I2C1->SR1,
        I2C1->SR2,
        I2C1->CR1,
        I2C1->DR);

    snx_println("[MPU] I2C comm failed!");
    return MPU_ERR_COMM;
}
    if (who != MPU_WHO_AM_I_VAL) {
        snx_printf("[MPU] WHO_AM_I=0x%02X expected 0x68\r\n", who);
        return MPU_ERR_NOTFOUND;
    }
    snx_printf("[MPU] WHO_AM_I=0x%02X OK\r\n", who);

    I2C1_Init(I2C_SPEED_FAST);

    snx_println("[MPU] Initialised: 1kHz, ±2g, ±250°/s, DLPF=184Hz");
    return MPU_OK;
}

/* ============================================================
 * Read raw 14-byte burst (accel + temp + gyro)
 * ============================================================ */
MPU_Status_t MPU6050_Read_Raw(MPU_RawData_t *raw)
{
    uint8_t buf[14];
    if (I2C1_Read(MPU6050_I2C_ADDR, MPU_REG_ACCEL_XOUT_H, buf, 14) != I2C_OK) {
        return MPU_ERR_COMM;
    }
    /* Combine bytes – big-endian */
    raw->ax   = (int16_t)((buf[0]  << 8) | buf[1]);
    raw->ay   = (int16_t)((buf[2]  << 8) | buf[3]);
    raw->az   = (int16_t)((buf[4]  << 8) | buf[5]);
    raw->temp = (int16_t)((buf[6]  << 8) | buf[7]);
    raw->gx   = (int16_t)((buf[8]  << 8) | buf[9]);
    raw->gy   = (int16_t)((buf[10] << 8) | buf[11]);
    raw->gz   = (int16_t)((buf[12] << 8) | buf[13]);
    return MPU_OK;
}

/* ============================================================
 * Static calibration: average offsets over N samples
 * Sensor must be stationary on a flat surface.
 * Expected: ax≈0, ay≈0, az≈+1g (+16384 LSB), gx/gy/gz≈0
 * ============================================================ */
MPU_Status_t MPU6050_Calibrate(uint16_t num_samples)
{
    snx_printf("[MPU] Calibrating over %u samples – keep sensor STILL...\r\n", num_samples);
    delay_ms(500);

    int64_t sum_ax=0, sum_ay=0, sum_az=0;
    int64_t sum_gx=0, sum_gy=0, sum_gz=0;
    MPU_RawData_t raw;
    uint16_t valid = 0;

    for (uint16_t i = 0; i < num_samples; i++) {
        if (MPU6050_Read_Raw(&raw) == MPU_OK) {
            sum_ax += raw.ax;
            sum_ay += raw.ay;
            sum_az += raw.az;
            sum_gx += raw.gx;
            sum_gy += raw.gy;
            sum_gz += raw.gz;
            valid++;
        }
        delay_ms(2);  /* ~500 Hz during calibration */
    }

    if (valid < num_samples / 2) {
        snx_println("[MPU] Calibration failed: too few valid samples");
        return MPU_ERR_COMM;
    }

    g_mpu_cal.ax = (int16_t)(sum_ax / valid);
    g_mpu_cal.ay = (int16_t)(sum_ay / valid);
    g_mpu_cal.az = (int16_t)(sum_az / valid) - (int16_t)MPU6050_ACCEL_SCALE;  /* remove 1g */
    g_mpu_cal.gx = (int16_t)(sum_gx / valid);
    g_mpu_cal.gy = (int16_t)(sum_gy / valid);
    g_mpu_cal.gz = (int16_t)(sum_gz / valid);
    g_mpu_cal.calibrated = 1;

    snx_printf("[MPU] Cal offsets: ax=%d ay=%d az=%d gx=%d gy=%d gz=%d\r\n",
               g_mpu_cal.ax, g_mpu_cal.ay, g_mpu_cal.az,
               g_mpu_cal.gx, g_mpu_cal.gy, g_mpu_cal.gz);
    return MPU_OK;
}

/* ============================================================
 * Read calibrated raw data
 * ============================================================ */
MPU_Status_t MPU6050_Read_Calibrated(MPU_RawData_t *raw)
{
    MPU_Status_t r = MPU6050_Read_Raw(raw);
    if (r != MPU_OK) return r;

    if (g_mpu_cal.calibrated) {
        raw->ax -= g_mpu_cal.ax;
        raw->ay -= g_mpu_cal.ay;
        raw->az -= g_mpu_cal.az;
        raw->gx -= g_mpu_cal.gx;
        raw->gy -= g_mpu_cal.gy;
        raw->gz -= g_mpu_cal.gz;
    }
    return MPU_OK;
}

/* ============================================================
 * Convert raw to SI units
 * ============================================================ */
void MPU6050_Convert(const MPU_RawData_t *raw, MPU_SIData_t *si)
{
    si->ax_g   = (float)raw->ax / MPU6050_ACCEL_SCALE;
    si->ay_g   = (float)raw->ay / MPU6050_ACCEL_SCALE;
    si->az_g   = (float)raw->az / MPU6050_ACCEL_SCALE;
    si->gx_dps = (float)raw->gx / MPU6050_GYRO_SCALE;
    si->gy_dps = (float)raw->gy / MPU6050_GYRO_SCALE;
    si->gz_dps = (float)raw->gz / MPU6050_GYRO_SCALE;
    si->temp_c = (float)raw->temp / MPU6050_TEMP_SCALE + MPU6050_TEMP_OFFSET;
}

/* ============================================================
 * Self-test (basic WHO_AM_I check + read sanity)
 * ============================================================ */
MPU_Status_t MPU6050_SelfTest(void)
{
    uint8_t who = 0;
    I2C1_Read_Reg(MPU6050_I2C_ADDR, MPU_REG_WHO_AM_I, &who);
    if (who != MPU_WHO_AM_I_VAL) return MPU_ERR_NOTFOUND;

    MPU_RawData_t raw;
    for (int i = 0; i < 5; i++) {
        if (MPU6050_Read_Raw(&raw) != MPU_OK) return MPU_ERR_COMM;
        delay_ms(2);
    }
    /* Sanity: gravity should be 0.5g – 2g on one axis (sensor is upright) */
    MPU_SIData_t si;
    MPU6050_Convert(&raw, &si);
    float total_accel = si.ax_g * si.ax_g + si.ay_g * si.ay_g + si.az_g * si.az_g;
    /* sqrt(total) should be ≈ 1g ± 0.3g if stationary */
    if (total_accel < 0.4f || total_accel > 2.5f) return MPU_ERR_SELFTEST;

    return MPU_OK;
}
