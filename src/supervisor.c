/**
 * @file    supervisor.c
 * @brief   Autonomous 7-state supervisor FSM – SensiNerveX v2.0
 *
 * State machine:
 *
 *   IDLE ──────────────────────────────────────────────────────────┐
 *     │ (system ready)                                             │
 *     ▼                                                            │
 *   COLLECT ──(window full)──────────────────────────────────────► │
 *     │                     │ conf < ZONE1_THRESH                  │
 *     │ conf > ZONE2_THRESH ▼                                      │
 *     │              CONSENSUS ──(timeout/no peers)──► FALLBACK    │
 *     │                     │ (consensus label obtained)           │
 *     │                     ▼                                      │
 *     └──────────────► LABEL_BUFFER                                │
 *                           │ (buffer has MIN samples)             │
 *                           ▼                                      │
 *                        TRAIN ──(training done)──────────────────►│
 *                           │                                      │
 *                           ▼                                      │
 *                        FEDAVG ──(round complete)─────────────────┘
 *                           │
 *                           ▼
 *                        → COLLECT (next window)
 *
 *   FALLBACK: Standalone inference without federation.
 *             Triggers if LOW_CONF_STREAK_LIMIT exceeded OR no peers.
 *             Exits back to COLLECT after FL_RETRY_INTERVAL_MS.
 *
 * The FSM is designed to run without blocking:
 *   - COLLECT: triggers on TIM2 ISR (1kHz), flag set in main loop
 *   - CONSENSUS: sends query, polls for responses non-blocking
 *   - TRAIN: runs in main loop (no ISR contention)
 *   - FEDAVG: triggers after N training rounds
 */

#include "supervisor.h"
#include "stm32f405_regs.h"
#include "snx_config.h"
#include "system_init.h"
#include "mpu6050_driver.h"
#include "features.h"
#include "mlp.h"
#include "federation.h"
#include "sd_storage.h"
#include "uart_driver.h"
#include <string.h>
#include <math.h>

/* ============================================================
 * Sample ring buffer (double-buffered for overlap)
 * Placed in SRAM2 (non-critical, large, not DMA)
 * ============================================================ */
#define BUF_TOTAL   (SNX_WINDOW_SAMPLES * 2)   /* double buffer */

static float __attribute__((section(".sram2"))) g_buf_x[BUF_TOTAL];
static float __attribute__((section(".sram2"))) g_buf_y[BUF_TOTAL];
static float __attribute__((section(".sram2"))) g_buf_z[BUF_TOTAL];
static volatile uint32_t g_sample_idx = 0;
volatile uint32_t g_window_count_ready = 0;

/* Label ring buffer for training */
typedef struct {
    float feat[MLP_INPUT_SIZE];
    int   label;
} LabelledSample_t;

static LabelledSample_t __attribute__((section(".sram2")))
    g_label_buf[SNX_LABEL_BUFFER_MAX];
static volatile int g_label_head = 0;
static volatile int g_label_tail = 0;
static volatile int g_label_count = 0;

/* State variables */
static SNX_State_t    g_state = STATE_IDLE;
static uint32_t       g_state_entry_ts = 0;
static uint32_t       g_last_fed_ts    = 0;
static uint32_t       g_last_hb_ts     = 0;
static uint32_t       g_last_sd_ts     = 0;
static int            g_low_conf_streak = 0;
static uint32_t       g_total_windows  = 0;
static uint32_t       g_fed_train_count = 0;  /* trigger FedAvg every N trains */

/* Current inference output */
static float   g_last_feat[MLP_INPUT_SIZE];
static float   g_last_softmax[MLP_OUTPUT_SIZE];
static int     g_last_label    = -1;
static float   g_last_conf     = 0.0f;

/* TIM2 sample ready flag (set by ISR, cleared by supervisor) */
volatile uint8_t g_sample_ready = 0;

/* ============================================================
 * TIM2 ISR – fires at 1 kHz, reads MPU and fills buffer
 * NOTE: ISR is declared here; TIM2 is configured in supervisor_start()
 * ============================================================ */
void TIM2_IRQHandler(void)
{
    /* Clear UIF flag */
    TIM2->SR &= ~TIM_SR_UIF;

    /* Read MPU-6050 */
    MPU_RawData_t raw;
    if (MPU6050_Read_Calibrated(&raw) != MPU_OK) return;

    /* Timestamp and print raw to UART for dataset */
#if SNX_PRINT_RAW_VIBRATION
    /* Print every sample – 1 kHz data stream */
    /* This is the open dataset output – capture with serial logger */
    UART_Print_RawIMU(millis(), raw.ax, raw.ay, raw.az,
                      raw.gx, raw.gy, raw.gz, raw.temp);
#endif

    /* Convert to g */
    MPU_SIData_t si;
    MPU6050_Convert(&raw, &si);

    /* Fill circular buffer */
    uint32_t idx = g_sample_idx % BUF_TOTAL;
    g_buf_x[idx] = si.ax_g;
    g_buf_y[idx] = si.ay_g;
    g_buf_z[idx] = si.az_g;
    g_sample_idx++;

    /* SD card raw log (buffered, minimal overhead in ISR) */
 /*    Storage_Log_RawIMU(
    millis(),
    raw.ax, raw.ay, raw.az,
    raw.gx, raw.gy, raw.gz,
    raw.temp
    ); */
    /* Offload to main loop via flag – avoid SD SPI in ISR */

    /* Signal window ready every WINDOW_SAMPLES samples */
    if (g_sample_idx % SNX_WINDOW_SAMPLES == 0) {
        g_window_count_ready++;
    }
}

/* ============================================================
 * TIM2 Configuration: 1 kHz interrupt
 * TIM2 is on APB1 (42 MHz) → TIM clock = 84 MHz (x2 if APB div != 1)
 * PSC=83, ARR=999: 84MHz / (84 * 1000) = 1 kHz
 * ============================================================ */
static void tim2_init_1kHz(void)
{
    RCC->APB1ENR |= RCC_APB1ENR_TIM2EN;
    (void)RCC->APB1ENR;

    TIM2->CR1  = 0;
    TIM2->PSC  = 83;       /* 84 MHz / (83+1) = 1 MHz timer clock */
    TIM2->ARR  = 999;      /* 1 MHz / (999+1) = 1 kHz overflow    */
    TIM2->EGR  = TIM_EGR_UG;   /* Force update to load PSC/ARR    */
    TIM2->SR   = 0;
    TIM2->DIER = TIM_DIER_UIE;  /* Update interrupt enable         */
    TIM2->CR1  = TIM_CR1_CEN | TIM_CR1_ARPE;

    NVIC_SET_PRIORITY(IRQ_TIM2, 2);   /* Higher priority than UART */
    NVIC_IRQ_ENABLE(IRQ_TIM2);

    snx_println("[TIM2] 1 kHz sample timer running");
}

/* ============================================================
 * FSM state transition
 * ============================================================ */
static void transition(SNX_State_t new_state)
{
    const char *names[] = {
        "IDLE", "COLLECT", "CONSENSUS", "LABEL_BUFFER",
        "TRAIN", "FEDAVG", "FALLBACK"
    };
    snx_printf("[FSM] %s → %s (ts=%u)\r\n",
               names[g_state], names[new_state], millis());
    Storage_Log_Event(names[new_state]);
    g_state = new_state;
    g_state_entry_ts = millis();
}

/* ============================================================
 * Label buffer operations
 * ============================================================ */
static void label_buf_push(const float *feat, int label)
{
    if (g_label_count >= SNX_LABEL_BUFFER_MAX) {
        /* Overwrite oldest (FIFO) */
        g_label_tail = (g_label_tail + 1) % SNX_LABEL_BUFFER_MAX;
        g_label_count--;
    }
    memcpy(g_label_buf[g_label_head].feat, feat, sizeof(float) * MLP_INPUT_SIZE);
    g_label_buf[g_label_head].label = label;
    g_label_head = (g_label_head + 1) % SNX_LABEL_BUFFER_MAX;
    g_label_count++;
}

static int label_buf_count(void) { return g_label_count; }

/* Build training arrays from label buffer */
static void label_buf_to_arrays(float feats[][MLP_INPUT_SIZE], int *labels, int n)
{
    int idx = g_label_tail;
    for (int i = 0; i < n && i < g_label_count; i++) {
        memcpy(feats[i], g_label_buf[idx].feat, sizeof(float) * MLP_INPUT_SIZE);
        labels[i] = g_label_buf[idx].label;
        idx = (idx + 1) % SNX_LABEL_BUFFER_MAX;
    }
}

/* ============================================================
 * Get window pointer (with 50% overlap)
 * Returns pointer to the last SNX_WINDOW_SAMPLES in the circular buffer
 * ============================================================ */
static void get_window(float *wx, float *wy, float *wz)
{
    uint32_t end_idx = g_sample_idx;
    uint32_t start   = (end_idx >= SNX_WINDOW_SAMPLES) ?
                       (end_idx - SNX_WINDOW_SAMPLES) : 0;
    for (uint32_t i = 0; i < SNX_WINDOW_SAMPLES; i++) {
        uint32_t src = (start + i) % BUF_TOTAL;
        wx[i] = g_buf_x[src];
        wy[i] = g_buf_y[src];
        wz[i] = g_buf_z[src];
    }
}

/* Scratch window arrays (SRAM2) */
static float __attribute__((section(".sram2"))) g_win_x[SNX_WINDOW_SAMPLES];
static float __attribute__((section(".sram2"))) g_win_y[SNX_WINDOW_SAMPLES];
static float __attribute__((section(".sram2"))) g_win_z[SNX_WINDOW_SAMPLES];

/* ============================================================
 * SUPERVISOR INIT
 * ============================================================ */
void Supervisor_Init(void)
{
    g_state           = STATE_IDLE;
    g_sample_idx      = 0;
    g_window_count_ready = 0;
    g_low_conf_streak = 0;
    g_total_windows   = 0;
    g_fed_train_count = 0;
    g_label_head = g_label_tail = g_label_count = 0;
    memset(g_last_feat, 0, sizeof(g_last_feat));
    memset(g_last_softmax, 0, sizeof(g_last_softmax));
}

/* ============================================================
 * SUPERVISOR START – called after all inits complete
 * ============================================================ */
void Supervisor_Start(void)
{
    tim2_init_1kHz();
    transition(STATE_COLLECT);
    snx_println("[SUP] Supervisor started. Collecting vibration data...");
}

/* ============================================================
 * MAIN FSM TICK – called from main() loop
 * ============================================================ */
void Supervisor_Tick(void)
{
    uint32_t now = millis();

    /* ---- Periodic tasks (state-independent) ---- */

    /* Heartbeat to federation peers */
    if (now - g_last_hb_ts > SNX_HEARTBEAT_MS) {
        Fed_Send_Heartbeat((uint8_t)g_state);
        g_last_hb_ts = now;
    }

    /* Poll federation RX */
    Fed_Poll();

    /* Watchdog feed */
    IWDG_Feed();

    /* Status blink: LED pattern = state number */
    /* (handled by led_tick in main) */

    /* ---- FSM states ---- */
    switch (g_state) {

        /* ================================================== */
        case STATE_IDLE:
        /* System initialising – wait for first window */
            if (g_window_count_ready > 0) {
                g_window_count_ready--;
                transition(STATE_COLLECT);
            
            }
            break;

        /* ================================================== */
        case STATE_COLLECT:
        /* Normal operation: wait for window, infer, decide */

            if (g_window_count_ready == 0)
                 break;
            g_window_count_ready--;
            g_total_windows++;

            /* Get window */
            get_window(g_win_x, g_win_y, g_win_z);

            /* Feature extraction */
            Features_Extract(g_win_x, g_win_y, g_win_z,
                             SNX_WINDOW_SAMPLES, g_last_feat);

            /* Inference */
            MLP_Predict(g_last_feat, g_last_softmax);

            /* Find best class */
            g_last_label = 0;
            g_last_conf  = g_last_softmax[0];
            for (int i = 1; i < MLP_OUTPUT_SIZE; i++) {
                if (g_last_softmax[i] > g_last_conf) {
                    g_last_conf  = g_last_softmax[i];
                    g_last_label = i;
                }
            }

#if SNX_PRINT_INFERENCE
            UART_Print_Inference(now, g_last_softmax, g_last_label, g_last_conf);
#endif
#if SNX_PRINT_FEATURES
            Features_Print(now, g_last_feat, g_last_label, g_last_conf);
#endif
            /* SD feature log */
            if (now - g_last_sd_ts > 500) {
                Storage_Log_Features(now, g_last_feat, g_last_label, g_last_conf);
                g_last_sd_ts = now;
            }

            /* Confidence routing */
            if (1) {
                /* High confidence: accept label autonomously */
                g_low_conf_streak = 0;
                label_buf_push(g_last_feat, g_last_label);
                LED_Status_On();

                /* Trigger training when buffer ready */
                if (label_buf_count() >= 10)
                {
                    transition(STATE_TRAIN);
                }
                else
                {
                    transition(STATE_LABEL_BUFFER);
                }

            } else if (g_last_conf >= SNX_CONF_ZONE1_THRESH) {
                /* Medium confidence: check peers */
                if (Fed_Count_Live_Peers() > 0) {
                    transition(STATE_CONSENSUS);
                } else {
                    /* No peers – treat as high confidence or fall back */
                    g_low_conf_streak++;
                    if (g_low_conf_streak >= SNX_LOW_CONF_STREAK) {
                        snx_println("[SUP] Low conf streak limit → FALLBACK");
                        transition(STATE_FALLBACK);
                    } else {
                        label_buf_push(g_last_feat, g_last_label);
                        if (label_buf_count() >= SNX_LABEL_BUFFER_MIN)
                            transition(STATE_TRAIN);
                        /* else stay in COLLECT */
                    }
                }

            } else {
                /* Low confidence: definitely need consensus */
                g_low_conf_streak++;
                if (g_low_conf_streak >= SNX_LOW_CONF_STREAK) {
                    snx_println("[SUP] Persistent low confidence → FALLBACK");
                    transition(STATE_FALLBACK);
                } else if (Fed_Count_Live_Peers() > 0) {
                    transition(STATE_CONSENSUS);
                } else {
                    snx_printf("[SUP] Low conf (%.2f), no peers\r\n", g_last_conf);
                }
            }
            break;

        /* ================================================== */
        case STATE_CONSENSUS:
        /* Request label consensus from peer nodes */

            /* Send query on entry (first tick in this state) */
            if (now - g_state_entry_ts < 10) {
                Fed_Query_Label(g_last_feat);
            }

            /* Wait for consensus responses */
            {
                float cons_conf = 0.0f;
                int   cons_label = Fed_Get_Consensus(g_last_feat, &cons_conf);

                if (cons_label >= 0) {
                    snx_printf("[SUP] Consensus: label=%d conf=%.3f\r\n",
                               cons_label, cons_conf);
                    g_last_label = cons_label;
                    g_last_conf  = cons_conf;
                    g_low_conf_streak = 0;

                    label_buf_push(g_last_feat, cons_label);
                    if (label_buf_count() >= SNX_LABEL_BUFFER_MIN)
                        transition(STATE_TRAIN);
                    else
                        transition(STATE_LABEL_BUFFER);
                } else {
                    snx_println("[SUP] Consensus failed → FALLBACK");
                    transition(STATE_FALLBACK);
                }
            }
            break;

        /* ================================================== */
        case STATE_LABEL_BUFFER:

    if (g_window_count_ready > 0){
    g_window_count_ready--;

        get_window(g_win_x, g_win_y, g_win_z);

        Features_Extract(
            g_win_x,
            g_win_y,
            g_win_z,
            SNX_WINDOW_SAMPLES,
            g_last_feat
        );

        float conf = 0.0f;
        int lbl = MLP_Classify(g_last_feat, &conf);

        /* Commissioning mode */
        label_buf_push(g_last_feat, lbl);

        snx_printf(
            "[SUP] Buffer: %d/%d samples (conf=%.3f)\r\n",
            label_buf_count(),
            SNX_LABEL_BUFFER_MIN,
            conf
        );
    }

    if (label_buf_count() >= SNX_LABEL_BUFFER_MIN) {
        transition(STATE_TRAIN);
    }

    if (now - g_state_entry_ts > 60000) {
        snx_println("[SUP] Label buffer timeout → FALLBACK");
        transition(STATE_FALLBACK);
    }

    break;

        /* ================================================== */
        case STATE_TRAIN: {
        /* On-device backpropagation from label buffer */
            snx_println("[DBG] ENTER TRAIN");
            int n = label_buf_count();
            n = (n > SNX_LABEL_BUFFER_MAX) ? SNX_LABEL_BUFFER_MAX : n;

            static float __attribute__((section(".sram2")))
                train_feats[SNX_LABEL_BUFFER_MAX][MLP_INPUT_SIZE];
            static int train_labels[SNX_LABEL_BUFFER_MAX];

            label_buf_to_arrays(train_feats, train_labels, n);

            snx_printf("[SUP] Training: %d samples, %d epochs\r\n",
                       n, MLP_MAX_LOCAL_EPOCHS);

            uint32_t t0 = micros();
            float loss = MLP_Train_Batch(
                (const float (*)[MLP_INPUT_SIZE])train_feats,
                train_labels, n, MLP_MAX_LOCAL_EPOCHS);
            uint32_t dur = micros() - t0;

            /* Validate weights haven't diverged */
            if (!MLP_Weights_Valid()) {
                snx_println("[SUP] NaN/Inf in weights after training! Re-init Xavier.");
                MLP_Init_Xavier();
                transition(STATE_FALLBACK);
                break;
            }

            snx_printf("[SUP] Training done: loss=%.4f time=%uus\r\n", loss, dur);
            Storage_Save_Weights();
            Storage_Log_Training(now, g_fed_train_count, loss, 0.0f, dur);

            g_fed_train_count++;
            /* Clear label buffer after successful training */
            g_label_head = g_label_tail = g_label_count = 0;
            g_low_conf_streak = 0;

            /* Every 5 training rounds, do FedAvg */
            if (g_fed_train_count % 5 == 0) {
                transition(STATE_FEDAVG);
            } else {
                transition(STATE_COLLECT);
            }
            break;
        }

        /* ================================================== */
        case STATE_FEDAVG: {
        /* Federated averaging with peers */
            snx_println("[SUP] Starting FedAvg round...");

            /* Broadcast our weights */
            Fed_Push_Weights();

            /* Wait for peer weights (timeout = FED_UART_TIMEOUT_MS) */
            uint32_t wait_start = millis();
            while (millis() - wait_start < FED_UART_TIMEOUT_MS) {
                Fed_Poll();
                IWDG_Feed();
            }

            /* Aggregate */
            int peers = Fed_Do_FedAvg();
            snx_printf("[SUP] FedAvg complete: aggregated %d peers\r\n", peers);

            /* Save merged weights */
            Storage_Save_Weights();
            MLP_Print_Stats();

            g_last_fed_ts = millis();
            transition(STATE_COLLECT);
            break;
        }

        /* ================================================== */
        case STATE_FALLBACK:
        /* Standalone inference without federation trust */
            if (g_window_count_ready>0) {
                g_window_count_ready--;
                get_window(g_win_x, g_win_y, g_win_z);
                Features_Extract(g_win_x, g_win_y, g_win_z,
                                 SNX_WINDOW_SAMPLES, g_last_feat);
                float conf = 0.0f;
                int   lbl  = MLP_Classify(g_last_feat, &conf);
                snx_printf("[FALLBACK] label=%d conf=%.3f\r\n", lbl, conf);
                UART_Print_Inference(now, g_last_softmax, lbl, conf);
                LED_Status_Off();
            }
            /* Retry federation after interval */
            if (now - g_state_entry_ts > FED_RETRY_INTERVAL_MS) {
                snx_println("[SUP] Retrying after FALLBACK...");
                g_low_conf_streak = 0;
                transition(STATE_COLLECT);
            }
            break;
    }
}

/* ============================================================
 * Status accessors
 * ============================================================ */
SNX_State_t Supervisor_Get_State(void)   { return g_state; }
int         Supervisor_Get_Label(void)   { return g_last_label; }
float       Supervisor_Get_Conf(void)    { return g_last_conf; }
uint32_t    Supervisor_Window_Count(void){ return g_total_windows; }
