/**
 * @file    system_init.h
 * @brief   System initialisation, timing, LED, and IWDG API
 */
#ifndef SYSTEM_INIT_H
#define SYSTEM_INIT_H

#include <stdint.h>

void     SystemInit(void);
void     SysTick_Init(void);
void     DWT_Init(void);
void     GPIO_Init_All(void);
void     IWDG_Init(void);
void     IWDG_Feed(void);

uint32_t millis(void);
void     delay_ms(uint32_t ms);
void     delay_us(uint32_t us);
uint32_t micros(void);

void     LED_Blue_On(void);
void     LED_Blue_Off(void);
void     LED_Blue_Toggle(void);
void     LED_Status_On(void);
void     LED_Status_Off(void);
void     LED_Status_Toggle(void);
void     LED_Blink(uint8_t n);

#endif /* SYSTEM_INIT_H */
