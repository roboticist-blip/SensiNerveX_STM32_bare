/**
 * @file    uart_driver.c
 * @brief   UART driver for STM32F405 – bare-metal
 *
 * USART2 (PA2/PA3): Debug terminal + dataset telemetry (115200 baud)
 * USART3 (PB10/PB11): Federation bus (115200 baud)
 *
 * TX: Blocking (polling) – simple and deterministic for telemetry
 * RX: Ring-buffer interrupt-driven – non-blocking for federation
 *
 * printf() is redirected to USART2 via _write() syscall override.
 *
 * Telemetry output is structured so it can be captured by any
 * serial terminal (minicom, putty, screen, pyserial) and saved
 * to CSV for the open dataset.
 */

#include "uart_driver.h"
#include "stm32f405_regs.h"
#include "snx_config.h"
#include <stdarg.h>
#include <string.h>

/* ============================================================
 * Ring Buffer (RX, interrupt-driven)
 * ============================================================ */
#define UART_RX_BUF_SIZE    256
#define UART_TX_BUF_SIZE    512

typedef struct {
    volatile uint8_t  buf[UART_RX_BUF_SIZE];
    volatile uint16_t head;
    volatile uint16_t tail;
} RingBuf_t;

static RingBuf_t g_uart2_rx;
static RingBuf_t g_uart3_rx;

/* ============================================================
 * BRR calculation helper
 * USARTDIV = PCLK / (16 * Baud) for OVER8=0
 * BRR = integer(USARTDIV)*16 + round(frac(USARTDIV)*16)
 * For PCLK1=42MHz, Baud=115200:
 *   USARTDIV = 42000000 / (16*115200) = 22.786...
 *   Mantissa = 22, Fraction = round(0.786*16) = 13 → BRR = (22<<4)|13 = 0x16D
 * For PCLK2=84MHz, Baud=115200:
 *   USARTDIV = 84000000 / (16*115200) = 45.573...
 *   Mantissa = 45, Fraction = round(0.573*16) = 9  → BRR = (45<<4)|9  = 0x2D9
 * ============================================================ */
static uint32_t calc_brr(uint32_t pclk, uint32_t baud)
{
    uint32_t divider = (pclk + (baud / 2)) / baud;  /* round */
    /* divider = Mantissa*16 + Fraction already */
    return divider;
}

/* ============================================================
 * USART2 Init (debug/telemetry, PCLK1 = 42 MHz)
 * ============================================================ */
void UART2_Init(uint32_t baud)
{
    /* Enable USART2 clock */
    RCC->APB1ENR |= RCC_APB1ENR_USART2EN;
    (void)RCC->APB1ENR;

    USART2->CR1 = 0;   /* disable while configuring */

    USART2->BRR = calc_brr(SNX_PCLK1_HZ, baud);

    USART2->CR1 = USART_CR1_TE     |   /* transmitter enable                */
                  USART_CR1_RE     |   /* receiver enable                   */
                  USART_CR1_RXNEIE |   /* RX interrupt                      */
                  USART_CR1_UE;        /* USART enable                      */

    USART2->CR2 = 0;   /* 1 stop bit */
    USART2->CR3 = 0;   /* no flow control */

    /* Clear ring buffer */
    g_uart2_rx.head = g_uart2_rx.tail = 0;

    /* Enable NVIC for USART2 */
    NVIC_SET_PRIORITY(IRQ_USART2, 5);
    NVIC_IRQ_ENABLE(IRQ_USART2);
}

/* ============================================================
 * USART3 Init (federation, PCLK1 = 42 MHz)
 * ============================================================ */
void UART3_Init(uint32_t baud)
{
    RCC->APB1ENR |= RCC_APB1ENR_USART3EN;
    (void)RCC->APB1ENR;

    USART3->CR1 = 0;
    USART3->BRR = calc_brr(SNX_PCLK1_HZ, baud);
    USART3->CR1 = USART_CR1_TE     |
                  USART_CR1_RE     |
                  USART_CR1_RXNEIE |
                  USART_CR1_UE;
    USART3->CR2 = 0;
    USART3->CR3 = 0;

    g_uart3_rx.head = g_uart3_rx.tail = 0;

    NVIC_SET_PRIORITY(IRQ_USART3, 5);
    NVIC_IRQ_ENABLE(IRQ_USART3);
}

/* ============================================================
 * ISRs
 * ============================================================ */
void USART2_IRQHandler(void)
{
    if (USART2->SR & USART_SR_RXNE) {
        uint8_t byte = (uint8_t)(USART2->DR & 0xFF);
        uint16_t next = (g_uart2_rx.head + 1) & (UART_RX_BUF_SIZE - 1);
        if (next != g_uart2_rx.tail) {
            g_uart2_rx.buf[g_uart2_rx.head] = byte;
            g_uart2_rx.head = next;
        }
    }
    /* Clear errors */
    if (USART2->SR & (USART_SR_ORE | USART_SR_FE | USART_SR_NF)) {
        (void)USART2->DR;
    }
}

void USART3_IRQHandler(void)
{
    if (USART3->SR & USART_SR_RXNE) {
        uint8_t byte = (uint8_t)(USART3->DR & 0xFF);
        uint16_t next = (g_uart3_rx.head + 1) & (UART_RX_BUF_SIZE - 1);
        if (next != g_uart3_rx.tail) {
            g_uart3_rx.buf[g_uart3_rx.head] = byte;
            g_uart3_rx.head = next;
        }
    }
    if (USART3->SR & (USART_SR_ORE | USART_SR_FE | USART_SR_NF)) {
        (void)USART3->DR;
    }
}

/* ============================================================
 * Low-level TX – single byte, blocking
 * ============================================================ */
static inline void uart2_putc(uint8_t c)
{
    while (!(USART2->SR & USART_SR_TXE)) {}
    USART2->DR = c;
}

static inline void uart3_putc(uint8_t c)
{
    while (!(USART3->SR & USART_SR_TXE)) {}
    USART3->DR = c;
}

/* ============================================================
 * TX – string
 * ============================================================ */
void UART2_Write(const char *str)
{
    while (*str) uart2_putc((uint8_t)*str++);
}

void UART3_Write(const char *str)
{
    while (*str) uart3_putc((uint8_t)*str++);
}

/* TX – binary blob */
void UART2_Write_Bin(const uint8_t *data, uint16_t len)
{
    for (uint16_t i = 0; i < len; i++) uart2_putc(data[i]);
}

void UART3_Write_Bin(const uint8_t *data, uint16_t len)
{
    for (uint16_t i = 0; i < len; i++) uart3_putc(data[i]);
}

/* ============================================================
 * RX – non-blocking read from ring buffer
 * ============================================================ */
int UART2_Read_Byte(uint8_t *byte)
{
    if (g_uart2_rx.head == g_uart2_rx.tail) return 0;  /* empty */
    *byte = g_uart2_rx.buf[g_uart2_rx.tail];
    g_uart2_rx.tail = (g_uart2_rx.tail + 1) & (UART_RX_BUF_SIZE - 1);
    return 1;
}

int UART3_Read_Byte(uint8_t *byte)
{
    if (g_uart3_rx.head == g_uart3_rx.tail) return 0;
    *byte = g_uart3_rx.buf[g_uart3_rx.tail];
    g_uart3_rx.tail = (g_uart3_rx.tail + 1) & (UART_RX_BUF_SIZE - 1);
    return 1;
}

/* Read N bytes with timeout (ms), returns bytes read */
uint16_t UART3_Read_Timeout(uint8_t *buf, uint16_t len, uint32_t timeout_ms)
{
    extern uint32_t millis(void);
    uint32_t start = millis();
    uint16_t received = 0;
    while (received < len) {
        uint8_t b;
        if (UART3_Read_Byte(&b)) {
            buf[received++] = b;
        } else if ((millis() - start) > timeout_ms) {
            break;
        }
    }
    return received;
}

uint16_t UART2_RX_Available(void)
{
    return (g_uart2_rx.head - g_uart2_rx.tail) & (UART_RX_BUF_SIZE - 1);
}

uint16_t UART3_RX_Available(void)
{
    return (g_uart3_rx.head - g_uart3_rx.tail) & (UART_RX_BUF_SIZE - 1);
}

void UART3_RX_Flush(void)
{
    g_uart3_rx.head = g_uart3_rx.tail = 0;
}

/* ============================================================
 * Minimal printf implementation (redirected to UART2)
 * Supports: %d, %u, %x, %X, %f, %s, %c, %02d, %08x etc.
 * ============================================================ */

/* Integer to string helpers */
static void uint_to_str(uint32_t val, char *buf, int base, int uppercase)
{
    static const char digits_lower[] = "0123456789abcdef";
    static const char digits_upper[] = "0123456789ABCDEF";
    const char *digits = uppercase ? digits_upper : digits_lower;
    char tmp[12];
    int i = 0;
    if (val == 0) { buf[0] = '0'; buf[1] = '\0'; return; }
    while (val > 0) {
        tmp[i++] = digits[val % base];
        val /= base;
    }
    int j = 0;
    while (i > 0) buf[j++] = tmp[--i];
    buf[j] = '\0';
}

static int float_to_str(float val, char *buf, int decimals)
{
    int pos = 0;
    if (val < 0) { buf[pos++] = '-'; val = -val; }
    uint32_t integer = (uint32_t)val;
    float frac = val - (float)integer;

    /* Integer part */
    char tmp[12];
    uint_to_str(integer, tmp, 10, 0);
    for (int i = 0; tmp[i]; i++) buf[pos++] = tmp[i];
    buf[pos++] = '.';

    /* Fractional part */
    for (int d = 0; d < decimals; d++) {
        frac *= 10.0f;
        int digit = (int)frac;
        buf[pos++] = '0' + digit;
        frac -= (float)digit;
    }
    buf[pos] = '\0';
    return pos;
}

/* Main print function – writes to UART2 */
void snx_printf(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);

    while (*fmt) {
        if (*fmt != '%') {
            uart2_putc((uint8_t)*fmt++);
            continue;
        }
        fmt++;  /* skip '%' */

        /* Parse flags and width */
        char pad_char = ' ';
        int  width = 0;
        int  precision = 4;  /* default float decimals */

        if (*fmt == '0') { pad_char = '0'; fmt++; }
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }
        if (*fmt == '.') {
            fmt++;
            precision = 0;
            while (*fmt >= '0' && *fmt <= '9') {
                precision = precision * 10 + (*fmt - '0');
                fmt++;
            }
        }

        char buf[32];
        int  len = 0;

        switch (*fmt) {
            case 'd': {
                int32_t v = va_arg(args, int32_t);
                if (v < 0) { uart2_putc('-'); v = -v; }
                uint_to_str((uint32_t)v, buf, 10, 0);
                len = strlen(buf);
                break;
            }
            case 'u': {
                uint32_t v = va_arg(args, uint32_t);
                uint_to_str(v, buf, 10, 0);
                len = strlen(buf);
                break;
            }
            case 'x': {
                uint32_t v = va_arg(args, uint32_t);
                uint_to_str(v, buf, 16, 0);
                len = strlen(buf);
                break;
            }
            case 'X': {
                uint32_t v = va_arg(args, uint32_t);
                uint_to_str(v, buf, 16, 1);
                len = strlen(buf);
                break;
            }
            case 'f': {
                double v = va_arg(args, double);
                float_to_str((float)v, buf, precision ? precision : 4);
                len = strlen(buf);
                break;
            }
            case 's': {
                const char *s = va_arg(args, const char*);
                while (*s) uart2_putc((uint8_t)*s++);
                fmt++;
                continue;
            }
            case 'c': {
                uart2_putc((uint8_t)va_arg(args, int));
                fmt++;
                continue;
            }
            case '%': {
                uart2_putc('%');
                fmt++;
                continue;
            }
            default:
                uart2_putc('%');
                uart2_putc((uint8_t)*fmt);
                fmt++;
                continue;
        }

        /* Pad left */
        for (int p = len; p < width; p++) uart2_putc((uint8_t)pad_char);
        /* Write value */
        for (int i = 0; i < len; i++) uart2_putc((uint8_t)buf[i]);

        fmt++;
    }
    va_end(args);
}

/* Newline shortcut */
void snx_println(const char *str)
{
    UART2_Write(str);
    uart2_putc('\r');
    uart2_putc('\n');
}

/* ============================================================
 * Telemetry helpers (structured output for dataset capture)
 * ============================================================ */

/** Print a CSV-formatted IMU raw sample line:
 *  timestamp_ms,ax_raw,ay_raw,az_raw,gx_raw,gy_raw,gz_raw,temp_raw
 */
void UART_Print_RawIMU(uint32_t ts_ms, int16_t ax, int16_t ay, int16_t az,
                       int16_t gx, int16_t gy, int16_t gz, int16_t temp)
{
    snx_printf("%u,%d,%d,%d,%d,%d,%d,%d\r\n",
               ts_ms, ax, ay, az, gx, gy, gz, temp);
}

/** Print feature vector in CSV:
 *  timestamp_ms,rms_x,rms_y,rms_z,peak_x,peak_y,peak_z,crest_x,kurtosis_z,centroid_z,zcr_z,label
 */
void UART_Print_Features(uint32_t ts_ms, const float *feat, int label, float conf)
{
    snx_printf("[FEAT] %u", ts_ms);
    for (int i = 0; i < 10; i++) snx_printf(",%0.4f", feat[i]);
    snx_printf(",%d,%0.4f\r\n", label, conf);
}

/** Print inference result */
void UART_Print_Inference(uint32_t ts_ms, const float *softmax, int pred_label, float confidence)
{
    static const char *labels[] = {"NORMAL", "IMBALANCE", "BEARING_FAULT"};
    snx_printf("[INF]  ts=%u | N=%0.4f I=%0.4f B=%0.4f | PRED=%s (%.1f%%)\r\n",
               ts_ms,
               softmax[0], softmax[1], softmax[2],
               labels[pred_label < 3 ? pred_label : 0],
               confidence * 100.0f);
}

/** Print training epoch summary */
void UART_Print_TrainingEpoch(uint32_t epoch, float loss, float acc, uint32_t duration_us)
{
    snx_printf("[TRAIN] epoch=%u loss=%0.6f acc=%0.4f time=%uus\r\n",
               epoch, loss, acc, duration_us);
}

/** Print federation event */
void UART_Print_FedEvent(const char *event, uint8_t node_id, uint32_t ts_ms)
{
    snx_printf("[FED]  ts=%u node=0x%02X %s\r\n", ts_ms, node_id, event);
}

/** Print system status banner */
void UART_Print_Banner(void)
{
    snx_println("\r\n");
    snx_println("╔══════════════════════════════════════════════════════════╗");
    snx_println("║          SensiNerveX v2.0  –  Federated Vibration AI    ║");
    snx_println("║          STM32F405RGT6 @ 168 MHz  |  Bare-Metal C       ║");
    snx_println("╠══════════════════════════════════════════════════════════╣");
    snx_printf ("║  Node ID : 0x%02X                                         ║\r\n", SNX_NODE_ID);
    snx_printf ("║  Version : %s                                       ║\r\n", SNX_VERSION_STRING);
    snx_println("║  MLP     : 10 → 16 → 3  (227 params)                    ║");
    snx_println("║  Dataset : Raw IMU streamed at 1 kHz via UART            ║");
    snx_println("║  Classes : 0=Normal  1=Imbalance  2=BearingFault         ║");
    snx_println("╠══════════════════════════════════════════════════════════╣");
    snx_println("║  UART2 (PA2/PA3): 115200 baud  – Debug + Dataset         ║");
    snx_println("║  UART3 (PB10/11): 115200 baud  – Federation Bus          ║");
    snx_println("║  I2C1  (PB6/PB7): MPU-6050 @ 1 kHz                      ║");
    snx_println("║  SPI1  (PA4-PA7): SD Card (FatFS)                        ║");
    snx_println("╠══════════════════════════════════════════════════════════╣");
    snx_println("║  RAW CSV HEADER (copy for dataset):                      ║");
    snx_println("║  ts_ms,ax,ay,az,gx,gy,gz,temp_raw                       ║");
    snx_println("╚══════════════════════════════════════════════════════════╝");
    snx_println("\r\n");
}

/* Redirect printf → UART2 via newlib _write */
int _write(int fd, char *ptr, int len)
{
    (void)fd;
    for (int i = 0; i < len; i++) uart2_putc((uint8_t)ptr[i]);
    return len;
}
