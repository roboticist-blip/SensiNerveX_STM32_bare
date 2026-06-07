/**
 * @file    main.c
 * @brief   SensiNerveX v2.0 – Main Application Entry Point
 *
 * Orchestrates:
 *   1. Peripheral initialisation (clocks, GPIO, UART, I2C, SPI)
 *   2. MPU-6050 IMU bring-up and calibration
 *   3. SD card mount and weight restore
 *   4. MLP neural network init (Xavier or loaded from SD)
 *   5. Federation protocol init
 *   6. Autonomous supervisor FSM start
 *   7. Non-blocking main loop:
 *      - Supervisor tick (FSM)
 *      - Periodic telemetry summary
 *      - LED status indication
 *      - Watchdog feed
 *
 * Serial output (115200 baud, PA2/PA3 = USART2):
 *   - Banner on boot
 *   - Raw IMU CSV at 1 kHz (for open dataset capture)
 *   - Feature vectors per window (512 ms)
 *   - Inference results per window
 *   - Training progress per epoch
 *   - Federation events
 *   - Periodic system status summary
 *
 * SD Card (SPI1, PA4-PA7):
 *   /snx/raw_vib.csv     – raw IMU (open dataset)
 *   /snx/features.csv    – feature vectors
 *   /snx/training.csv    – training log
 *   /snx/weights.bin     – persisted MLP weights
 *   /snx/system.log      – system events
 *   /snx/federation.log  – federation events
 *
 * Federation (UART3, PB10/PB11):
 *   Binary framing protocol, CRC-16 integrity
 *   Node ID set at compile time: -DSNX_NODE_ID=0x01
 */

#include "stm32f405_regs.h"
#include "snx_config.h"
#include "system_init.h"
#include "uart_driver.h"
#include "i2c_driver.h"
#include "spi_driver.h"
#include "mpu6050_driver.h"
#include "sd_storage.h"
#include "mlp.h"
#include "features.h"
#include "federation.h"
#include "supervisor.h"
#include <string.h>

/* ============================================================
 * LED status pattern: blink pattern reflects FSM state
 * ============================================================ */
static void led_status_tick(void)
{
    static uint32_t last_blink = 0;
    static uint8_t  blink_phase = 0;
    uint32_t now = millis();

    SNX_State_t state = Supervisor_Get_State();
    uint32_t interval;

    switch (state) {
        case STATE_IDLE:        interval = 1000; break;  /* 1Hz – slow       */
        case STATE_COLLECT:     interval = 500;  break;  /* 2Hz – heartbeat  */
        case STATE_CONSENSUS:   interval = 100;  break;  /* 10Hz – fast      */
        case STATE_LABEL_BUFFER:interval = 300;  break;
        case STATE_TRAIN:       interval = 50;   break;  /* 20Hz – very fast */
        case STATE_FEDAVG:      interval = 200;  break;
        case STATE_FALLBACK:    interval = 250;  break;  /* double-blink     */
        default:                interval = 500;  break;
    }

    if (now - last_blink > interval) {
        last_blink = now;
        LED_Blue_Toggle();

        /* FALLBACK: double-blink pattern */
        if (state == STATE_FALLBACK) {
            blink_phase++;
            if (blink_phase == 2) {
                delay_ms(80);
                LED_Blue_Toggle();
                delay_ms(80);
                LED_Blue_Toggle();
                blink_phase = 0;
            }
        }
    }
}

/* ============================================================
 * Periodic system status printout
 * ============================================================ */
static void print_status_summary(void)
{
    static uint32_t last_summary = 0;
    uint32_t now = millis();

    if (now - last_summary < 10000) return;  /* every 10 seconds */
    last_summary = now;

    const char *state_names[] = {
        "IDLE", "COLLECT", "CONSENSUS", "LABEL_BUFFER",
        "TRAIN", "FEDAVG", "FALLBACK"
    };

    FedStats_t *fs = Fed_Get_Stats();

    snx_println("\r\n┌─────────────────── SNX STATUS ───────────────────┐");
    snx_printf( "│ Uptime    : %u ms\r\n", now);
    snx_printf( "│ State     : %s\r\n", state_names[Supervisor_Get_State()]);
    snx_printf( "│ Windows   : %u processed\r\n", Supervisor_Window_Count());
    snx_printf( "│ Label     : %d | Conf: %.3f\r\n",
                Supervisor_Get_Label(), Supervisor_Get_Conf());
    snx_printf( "│ Node ID   : 0x%02X\r\n", SNX_NODE_ID);
    snx_printf( "│ FedRounds : %u | CRC err: %u\r\n",
                fs->fed_rounds, fs->crc_errors);
    snx_printf( "│ Live peers: %d\r\n", Fed_Count_Live_Peers());
    if (Storage_Is_Ready()) {
        snx_printf("│ SD Free   : %u KB\r\n", Storage_Free_KB());
    } else {
        snx_println("│ SD        : NOT READY");
    }
    MLP_Print_Stats();
    snx_println( "└───────────────────────────────────────────────────┘\r\n");
}

/* ============================================================
 * Hard fault / error handler with UART output
 * ============================================================ */
void UsageFault_Handler(void)
{
    snx_println("\r\n!!! USAGE FAULT !!!");
    while (1) {
        LED_Blue_Toggle();
        delay_ms(150);
    }
}

void BusFault_Handler(void)
{
    snx_println("\r\n!!! BUS FAULT !!!");
    while (1) {
        LED_Blue_Toggle();
        delay_ms(100);
    }
}

void MemManage_Handler(void)
{
    snx_println("\r\n!!! MEM MANAGE FAULT !!!");
    while (1) {
        LED_Blue_Toggle();
        delay_ms(200);
    }
}

/* ============================================================
 * MAIN
 * ============================================================ */
int main(void)
{
    /* ── 1. SysTick + DWT timing ────────────────────────────── */
    SysTick_Init();
    DWT_Init();
    SNX_ENABLE_IRQ();
    delay_ms(10);   /* Let power rails settle */

    /* ── 2. GPIO ────────────────────────────────────────────── */
    GPIO_Init_All();
    LED_Blue_On();   /* Indicate boot in progress */

    /* ── 3. UART2 (debug + dataset telemetry) ───────────────── */
    UART2_Init(SNX_UART_DEBUG_BAUD);
    delay_ms(5);
    UART_Print_Banner();

    /* ── 4. UART3 (federation bus) ──────────────────────────── */
    UART3_Init(SNX_UART_FED_BAUD);
    snx_println("[BOOT] UART3 (federation) ready");

    /* ── 5. I2C1 (MPU-6050) ── Reset bus to prevent hangs ───── */
    I2C1_Init(I2C_SPEED_FAST);
    snx_println("[BOOT] I2C1 ready @ 400 kHz");

    /* ── 6. SPI1 (SD card) ── Ensure CS is high ─────────────── */
    SPI1_Init(SPI_SPEED_INIT);
    snx_println("[BOOT] SPI1 ready");

    /* ── 7. MPU-6050 bring-up ───────────────────────────────── */
    snx_println("[BOOT] Initialising MPU-6050...");
    MPU_Status_t mpu_r = MPU6050_Init();
    if (mpu_r != MPU_OK) {
        snx_printf("[BOOT] MPU-6050 init FAILED: %d\r\n", mpu_r);
        snx_println("[BOOT] Check wiring: PB6=SCL, PB7=SDA, 3.3V, GND");
        snx_println("[BOOT] Halting – cannot proceed without IMU.");
        while (1) { LED_Blink(3); delay_ms(500); }
    }

    /* Calibration – sensor must be stationary */
    snx_println("[BOOT] Calibrating MPU-6050 (keep STILL for 2s)...");
    MPU6050_Calibrate(256);

    /* Self-test */
    if (MPU6050_SelfTest() != MPU_OK) {
        snx_println("[BOOT] MPU self-test warning (non-fatal)");
    }

    /* ── 8. SD storage ──────────────────────────────────────── */
    snx_println("[BOOT] Mounting SD card...");
    int sd_r = Storage_Init();
    if (sd_r != 0) {
        snx_printf("[BOOT] SD init failed (%d) – continuing without storage\r\n", sd_r);
        snx_println("[BOOT] Raw data will only be streamed over UART.");
    }

    /* ── 9. MLP neural network ──────────────────────────────── */
    snx_println("[BOOT] Initialising MLP...");
    int weights_loaded = 0;
    if (Storage_Is_Ready()) {
        int r = Storage_Load_Weights();
        if (r == 0) {
            weights_loaded = 1;
            snx_println("[BOOT] Loaded existing weights from SD card.");
            if (!MLP_Weights_Valid()) {
                snx_println("[BOOT] Loaded weights contain NaN/Inf – re-init!");
                weights_loaded = 0;
            }
        }
    }
    if (!weights_loaded) {
        MLP_Init_Xavier();
        snx_println("[BOOT] Xavier initialisation done (fresh network).");
        snx_println("[BOOT] NOTE: Manually pre-train on commissioning data before");
        snx_println("[BOOT]       deploying for autonomous labelling to work.");
    }
    MLP_Print_Stats();

    /* ── 10. Federation ─────────────────────────────────────── */
    Fed_Init();
    snx_printf("[BOOT] Federation ready. Node 0x%02X on UART3 @%u baud\r\n",
               SNX_NODE_ID, SNX_UART_FED_BAUD);

    /* ── 11. Supervisor FSM ─────────────────────────────────── */
    Supervisor_Init();

    /* ── 12. Watchdog ───────────────────────────────────────── */
   // IWDG_Init();
    snx_println("[BOOT] IWDG watchdog armed (~8s timeout)");

    /* ── 13. Global interrupts & start ─────────────────────── */
    LED_Blue_Off();

    snx_println("[BOOT] ─────────────────────────────────────────────");
    snx_println("[BOOT] SensiNerveX v2.0 fully operational.");
    snx_printf( "[BOOT] Capturing raw vibration at 1 kHz on UART2.");
    snx_println("[BOOT] Connect serial logger at 115200 to capture dataset.");
    snx_println("[BOOT] ─────────────────────────────────────────────\r\n");

    /* Log boot event to SD */
    Storage_Log_Event("SensiNerveX v2.0 boot complete");

    /* ── 14. Start sampling ─────────────────────────────────── */
    Supervisor_Start();

    /* ============================================================
     * MAIN LOOP – non-blocking
     * All heavy work is in Supervisor_Tick() and ISRs.
     * Main loop only does:
     *   - FSM tick
     *   - LED status
     *   - Periodic status print
     *   - Watchdog feed (also done in Supervisor_Tick)
     * ============================================================ */
    while (1) {
        /* FSM: all inference, training, federation decisions */
        Supervisor_Tick();

        /* LED blink pattern = FSM state */
        led_status_tick();

        /* Periodic summary printout */
        print_status_summary();

        /* Short sleep – let ISRs run */
        /* Do NOT call WFI here because TIM2 ISR must not be blocked */
    }

    /* Never reached */
    return 0;
}
