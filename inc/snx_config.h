/**
 * @file    snx_config.h
 * @brief   SensiNerveX v2.0 – Master System Configuration
 *          All compile-time parameters, pin assignments, and system constants.
 *
 * @author  SensiNerveX Research Project
 * @version 2.0.0
 * @date    2025
 *
 * Hardware: WeAct STM32F405RGT6 CoreBoard @ 168 MHz
 *           MPU-6050 (I2C1), SD Card (SPI1), UART2 (debug + federation)
 *
 * ============================================================
 *  PINOUT SUMMARY
 * ============================================================
 *  I2C1  : PB6 (SCL), PB7 (SDA)            → MPU-6050
 *  SPI1  : PA5 (CLK), PA6 (MISO), PA7 (MOSI), PA4 (CS) → SD Card
 *  USART2: PA2 (TX),  PA3 (RX)              → Debug + Federation
 *  USART3: PB10 (TX), PB11 (RX)             → Secondary Federation Bus
 *  GPIO  : PC13 (LED_BLUE on WeAct board)
 *          PA8  (STATUS_LED)
 *          PB0  (MPU_INT - interrupt from MPU-6050)
 *          PA0  (USER_BUTTON on WeAct board)
 * ============================================================
 */

#ifndef SNX_CONFIG_H
#define SNX_CONFIG_H

#include <stdint.h>
#include <stddef.h>

/* ============================================================
 * BUILD IDENTITY
 * ============================================================ */
#define SNX_VERSION_MAJOR       2
#define SNX_VERSION_MINOR       0
#define SNX_VERSION_PATCH       0
#define SNX_VERSION_STRING      "2.0.0"
#define SNX_PROJECT_NAME        "SensiNerveX"

/**
 * Node ID: Set per-node at compile time.
 * Node 1 = Master (initiates federation)
 * Node 2/3 = Clients
 * Override via: -DSNX_NODE_ID=0x02
 */
#ifndef SNX_NODE_ID
#define SNX_NODE_ID             0x01
#endif

/* ============================================================
 * CLOCK CONFIGURATION  (STM32F405, HSE=8MHz → PLL → 168MHz)
 * ============================================================ */
#define SNX_HSE_VALUE           8000000UL      /* WeAct board: 8 MHz crystal  */
#define SNX_PLL_M               4              /* VCO input = 8/4 = 2 MHz     */
#define SNX_PLL_N               168            /* VCO = 2 * 168 = 336 MHz     */
#define SNX_PLL_P               2              /* SYSCLK = 336/2 = 168 MHz    */
#define SNX_PLL_Q               7              /* USB OTG = 336/7 = 48 MHz    */
#define SNX_SYSCLK_HZ           168000000UL
#define SNX_AHB_DIV             1              /* HCLK  = 168 MHz             */
#define SNX_APB1_DIV            4              /* PCLK1 = 42 MHz (≤ 42 MHz)   */
#define SNX_APB2_DIV            2              /* PCLK2 = 84 MHz (≤ 84 MHz)   */
#define SNX_HCLK_HZ             (SNX_SYSCLK_HZ / SNX_AHB_DIV)
#define SNX_PCLK1_HZ            (SNX_HCLK_HZ  / SNX_APB1_DIV)
#define SNX_PCLK2_HZ            (SNX_HCLK_HZ  / SNX_APB2_DIV)

/* ============================================================
 * UART / SERIAL CONFIGURATION
 * ============================================================ */
#define SNX_UART_DEBUG_BAUD     115200UL       /* USART2: debug + telemetry   */
#define SNX_UART_FED_BAUD       115200UL       /* USART3: federation bus      */

/* ============================================================
 * MPU-6050 CONFIGURATION
 * ============================================================ */
#define MPU6050_I2C_ADDR        0x68           /* AD0 pin LOW  (default)      */
#define MPU6050_SAMPLE_RATE_HZ  1000           /* 1 kHz sampling              */
#define MPU6050_DLPF_CFG        1              /* 184 Hz BW, 2ms delay        */
#define MPU6050_GYRO_FS         0              /* ±250 °/s                    */
#define MPU6050_ACCEL_FS        0              /* ±2g                         */
/* LSB sensitivities (from datasheet) */
#define MPU6050_ACCEL_SCALE     16384.0f       /* LSB/g  for ±2g              */
#define MPU6050_GYRO_SCALE      131.0f         /* LSB/(°/s) for ±250°/s       */
#define MPU6050_TEMP_SCALE      340.0f
#define MPU6050_TEMP_OFFSET     36.53f

/* ============================================================
 * DATA ACQUISITION
 * ============================================================ */
#define SNX_WINDOW_SAMPLES      512            /* FFT/feature window size     */
#define SNX_OVERLAP_SAMPLES     256            /* 50% overlap                 */
#define SNX_NUM_AXES            3              /* X, Y, Z acceleration        */
#define SNX_FEATURE_DIM         10             /* Features fed to MLP input   */

/* Feature vector layout (indices 0-9):
 * [0] RMS_X       [1] RMS_Y       [2] RMS_Z
 * [3] PEAK_X      [4] PEAK_Y      [5] PEAK_Z
 * [6] CREST_X     [7] KURTOSIS_Z
 * [8] SPECTRAL_CENTROID_Z   [9] ZERO_CROSSING_RATE_Z  */

/* ============================================================
 * MACHINE LEARNING (MLP: 10 → 16 → 3)
 * ============================================================ */
#define MLP_INPUT_SIZE          SNX_FEATURE_DIM   /* 10                       */
#define MLP_HIDDEN_SIZE         16                /* Hidden neurons            */
#define MLP_OUTPUT_SIZE         3                 /* Classes: 0=Normal,        */
                                                  /*          1=Imbalance,     */
                                                  /*          2=Bearing Fault  */
#define MLP_TOTAL_PARAMS        (MLP_INPUT_SIZE * MLP_HIDDEN_SIZE + MLP_HIDDEN_SIZE + \
                                 MLP_HIDDEN_SIZE * MLP_OUTPUT_SIZE + MLP_OUTPUT_SIZE)
/* = 160 + 16 + 48 + 3 = 227 parameters */

#define MLP_LEARNING_RATE       0.01f
#define MLP_MOMENTUM            0.9f
#define MLP_L2_LAMBDA           0.0001f          /* L2 regularisation         */
#define MLP_MAX_LOCAL_EPOCHS    5
#define MLP_BATCH_SIZE          8                /* Mini-batch SGD            */

/* ============================================================
 * FEDERATED LEARNING
 * ============================================================ */
#define FED_MAX_NODES           3
#define FED_UART_TIMEOUT_MS     2000
#define FED_RETRY_INTERVAL_MS   30000
#define FED_MAGIC_HEADER        0xSNX2          /* Frame sync word             */
#define FED_FRAME_MAGIC         0x534E5832UL    /* "SNX2" in ASCII             */

/* Federation UART frame types */
#define FED_CMD_WEIGHT_PUSH     0x01            /* Send local weights          */
#define FED_CMD_WEIGHT_REQ      0x02            /* Request peer weights        */
#define FED_CMD_WEIGHT_ACK      0x03            /* Acknowledge receipt         */
#define FED_CMD_HEARTBEAT       0x04            /* Alive ping                  */
#define FED_CMD_LABEL_QUERY     0x05            /* Request label consensus     */
#define FED_CMD_LABEL_RESP      0x06            /* Label response              */
#define FED_CMD_STATUS_REQ      0x07            /* System status request       */
#define FED_CMD_STATUS_RESP     0x08            /* System status response      */

/* ============================================================
 * AUTONOMOUS SUPERVISOR THRESHOLDS
 * ============================================================ */
#define SNX_CONF_ZONE1_THRESH   0.65f     /* Below → request peer consensus   */
#define SNX_CONF_ZONE2_THRESH   0.80f     /* Above → accept label autonomously */
#define SNX_LOW_CONF_STREAK     15        /* Consecutive low-conf → FALLBACK  */
#define SNX_LABEL_BUFFER_MIN    30        /* Min labelled samples before train */
#define SNX_LABEL_BUFFER_MAX    200       /* Ring buffer size                  */
#define SNX_CONSENSUS_QUORUM    2         /* Min peers for consensus           */

/* ============================================================
 * SD CARD / FATFS
 * ============================================================ */
#define SNX_SD_SPI_BAUD_INIT    400000UL       /* Init: 400 kHz               */
#define SNX_SD_SPI_BAUD_FAST    12000000UL     /* Transfer: 12 MHz            */

/* File paths on SD card */
#define SNX_FILE_WEIGHTS        "0:/snx/weights.bin"
#define SNX_FILE_RAW_DATA       "0:/snx/raw_vib.csv"
#define SNX_FILE_FEATURES       "0:/snx/features.csv"
#define SNX_FILE_TRAINING_LOG   "0:/snx/training.csv"
#define SNX_FILE_SYSTEM_LOG     "0:/snx/system.log"
#define SNX_FILE_FED_LOG        "0:/snx/federation.log"

/* Weight file magic & version */
#define SNX_WEIGHT_MAGIC        0x534E5832UL    /* "SNX2"                     */
#define SNX_WEIGHT_VERSION      0x0200          /* v2.0                       */

/* ============================================================
 * TIMING
 * ============================================================ */
#define SNX_LOG_INTERVAL_MS     100            /* Serial telemetry rate        */
#define SNX_SD_FLUSH_INTERVAL   50             /* Flush SD every N windows     */
#define SNX_HEARTBEAT_MS        5000           /* Federation heartbeat         */
#define SNX_WATCHDOG_TIMEOUT_MS 8000           /* IWDG timeout                 */

/* ============================================================
 * HARDWARE GPIO ADDRESSES (raw register defs for bare-metal)
 * ============================================================ */
/* These are used by the startup/clock init; driver code uses
   the peripheral base addresses from the CMSIS headers.      */
#define SNX_LED_BLUE_PORT       GPIOC
#define SNX_LED_BLUE_PIN        13             /* Active LOW on WeAct board    */
#define SNX_LED_STATUS_PORT     GPIOA
#define SNX_LED_STATUS_PIN      8
#define SNX_BUTTON_PORT         GPIOA
#define SNX_BUTTON_PIN          0              /* USER button, active LOW      */
#define SNX_MPU_INT_PORT        GPIOB
#define SNX_MPU_INT_PIN         0

/* SPI1 (SD Card) */
#define SNX_SPI1_PORT           GPIOA
#define SNX_SPI1_CLK_PIN        5
#define SNX_SPI1_MISO_PIN       6
#define SNX_SPI1_MOSI_PIN       7
#define SNX_SD_CS_PORT          GPIOA
#define SNX_SD_CS_PIN           4

/* I2C1 (MPU-6050) */
#define SNX_I2C1_PORT           GPIOB
#define SNX_I2C1_SCL_PIN        6
#define SNX_I2C1_SDA_PIN        7

/* USART2 (Debug) */
#define SNX_USART2_PORT         GPIOA
#define SNX_USART2_TX_PIN       2
#define SNX_USART2_RX_PIN       3

/* USART3 (Federation) */
#define SNX_USART3_PORT         GPIOB
#define SNX_USART3_TX_PIN       10
#define SNX_USART3_RX_PIN       11

/* ============================================================
 * DEBUG OUTPUT CONTROL
 * ============================================================ */
#define SNX_DEBUG_VERBOSE       1    /* 0=minimal, 1=normal, 2=verbose        */
#define SNX_PRINT_RAW_VIBRATION 0    /* Print raw IMU to UART for dataset     */
#define SNX_PRINT_FEATURES      1    /* Print feature vector                  */
#define SNX_PRINT_INFERENCE     1    /* Print softmax output                  */
#define SNX_PRINT_TRAINING      1    /* Print loss per epoch                  */
#define SNX_PRINT_FEDERATION    1    /* Print federation events               */

/* ============================================================
 * MEMORY PLACEMENT MACROS
 * ============================================================ */
/* STM32F405 has 64KB CCM SRAM at 0x10000000 (not on DMA bus)  */
/* Use for weights, gradients – latency-critical buffers        */
#define PLACE_IN_CCM            __attribute__((section(".ccmram")))
#define PLACE_IN_FLASH          __attribute__((section(".rodata")))
#define SNX_ALIGN(n)            __attribute__((aligned(n)))

/* ============================================================
 * COMPILE-TIME ASSERTIONS
 * ============================================================ */
#define SNX_STATIC_ASSERT(cond, msg) \
    typedef char static_assertion_##msg[(cond) ? 1 : -1]

SNX_STATIC_ASSERT(MLP_TOTAL_PARAMS == 227, mlp_param_count_mismatch);
SNX_STATIC_ASSERT(SNX_FEATURE_DIM == MLP_INPUT_SIZE, feature_mlp_mismatch);

#endif /* SNX_CONFIG_H */
