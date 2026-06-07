/**
 * @file    uart_driver.h
 * @brief   UART driver API for SensiNerveX v2.0
 */
#ifndef UART_DRIVER_H
#define UART_DRIVER_H

#include <stdint.h>

/* Initialisation */
void     UART2_Init(uint32_t baud);
void     UART3_Init(uint32_t baud);

/* TX */
void     UART2_Write(const char *str);
void     UART3_Write(const char *str);
void     UART2_Write_Bin(const uint8_t *data, uint16_t len);
void     UART3_Write_Bin(const uint8_t *data, uint16_t len);

/* RX */
int      UART2_Read_Byte(uint8_t *byte);
int      UART3_Read_Byte(uint8_t *byte);
uint16_t UART3_Read_Timeout(uint8_t *buf, uint16_t len, uint32_t timeout_ms);
uint16_t UART2_RX_Available(void);
uint16_t UART3_RX_Available(void);
void     UART3_RX_Flush(void);

/* Formatted output (lightweight printf for UART2) */
void     snx_printf(const char *fmt, ...);
void     snx_println(const char *str);

/* Structured telemetry */
void     UART_Print_RawIMU(uint32_t ts_ms, int16_t ax, int16_t ay, int16_t az,
                           int16_t gx, int16_t gy, int16_t gz, int16_t temp);
void     UART_Print_Features(uint32_t ts_ms, const float *feat, int label, float conf);
void     UART_Print_Inference(uint32_t ts_ms, const float *softmax, int pred_label, float confidence);
void     UART_Print_TrainingEpoch(uint32_t epoch, float loss, float acc, uint32_t duration_us);
void     UART_Print_FedEvent(const char *event, uint8_t node_id, uint32_t ts_ms);
void     UART_Print_Banner(void);

/* ISRs (implemented in uart_driver.c, declared for linkage) */
void     USART2_IRQHandler(void);
void     USART3_IRQHandler(void);

#endif /* UART_DRIVER_H */
