/**
 * @file    features.c
 * @brief   Vibration feature extraction – SensiNerveX v2.0
 *
 * Computes 10 features from a 512-sample acceleration window (1 kHz, ±2g):
 *
 * Time-domain (cheap, computed directly):
 *   [0] RMS_X        – Root mean square of X acceleration
 *   [1] RMS_Y        – Root mean square of Y acceleration
 *   [2] RMS_Z        – Root mean square of Z acceleration
 *   [3] PEAK_X       – Max absolute value of X
 *   [4] PEAK_Y       – Max absolute value of Y
 *   [5] PEAK_Z       – Max absolute value of Z
 *   [6] CREST_FACTOR_X – Peak/RMS ratio (impulsiveness indicator)
 *   [7] KURTOSIS_Z   – 4th statistical moment (bearing fault sensitive)
 *
 * Spectral (lightweight, no FFT – use GOERTZEL for dominant frequency):
 *   [8] SPECTRAL_CENTROID_Z – Dominant frequency estimate via Goertzel
 *   [9] ZERO_CROSSING_RATE_Z – Zero crossing rate (frequency content proxy)
 *
 * All features are normalised to [0,1] range for MLP stability.
 * Normalisation bounds are empirically set for industrial vibration.
 *
 * Note: Full FFT-based features can be added later (use arm_rfft_fast_f32
 * from CMSIS-DSP if you add that library). The current set is proven
 * sufficient for 3-class discrimination in literature.
 */

#include "features.h"
#include "snx_config.h"
#include <math.h>
#include <string.h>

/* ============================================================
 * Normalisation bounds (tuned for industrial vibration at ±2g)
 * Adjust based on your real collected dataset.
 * ============================================================ */
#define FEAT_RMS_MAX        2.0f     /* g – unlikely to exceed 2g RMS         */
#define FEAT_PEAK_MAX       4.0f     /* g – clamp to 4g peak                  */
#define FEAT_CREST_MAX      15.0f    /* dimensionless crest factor             */
#define FEAT_KURTOSIS_MAX   10.0f    /* dimensionless kurtosis (normal≈3)      */
#define FEAT_CENTROID_MAX   500.0f   /* Hz – max frequency in spectrum         */
#define FEAT_ZCR_MAX        1.0f     /* normalised 0-1 (ratio)                 */

/* ============================================================
 * Goertzel algorithm: detect energy at frequency bin k
 * For a dominant frequency estimate:
 *   scan bins 1..N/2, find max energy → spectral centroid
 * We use a simplified version with 16 frequency bins.
 * ============================================================ */
static float goertzel_energy(const float *x, int N, int k)
{
    float coeff = 2.0f * cosf(2.0f * 3.14159265f * k / N);
    float s0 = 0.0f, s1 = 0.0f, s2 = 0.0f;
    for (int n = 0; n < N; n++) {
        s0 = x[n] + coeff * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    return (s1 * s1) + (s2 * s2) - coeff * s1 * s2;
}

/* ============================================================
 * Feature extraction main function
 * @param buf_x  float buffer of X acceleration, length WIN
 * @param buf_y  float buffer of Y acceleration, length WIN
 * @param buf_z  float buffer of Z acceleration, length WIN
 * @param WIN    window length (SNX_WINDOW_SAMPLES = 512)
 * @param feat   output float[SNX_FEATURE_DIM]
 * ============================================================ */
void Features_Extract(const float *buf_x, const float *buf_y, const float *buf_z,
                      int WIN, float *feat)
{
    /* ---- 1. Mean and variance passes (single pass for efficiency) ---- */
    double sum_ax=0, sum_ay=0, sum_az=0;
    double sum_ax2=0, sum_ay2=0, sum_az2=0;
    double sum_az4=0;   /* for kurtosis */
    float peak_x=0, peak_y=0, peak_z=0;

    for (int i = 0; i < WIN; i++) {
        float ax = buf_x[i], ay = buf_y[i], az = buf_z[i];
        float ax_abs = ax < 0 ? -ax : ax;
        float ay_abs = ay < 0 ? -ay : ay;
        float az_abs = az < 0 ? -az : az;

        sum_ax  += ax;  sum_ay  += ay;  sum_az  += az;
        sum_ax2 += (double)(ax * ax);
        sum_ay2 += (double)(ay * ay);
        sum_az2 += (double)(az * az);

        if (ax_abs > peak_x) peak_x = ax_abs;
        if (ay_abs > peak_y) peak_y = ay_abs;
        if (az_abs > peak_z) peak_z = az_abs;
    }

    double mean_z = sum_az / WIN;
    double rms_x  = sqrtf((float)(sum_ax2 / WIN));
    double rms_y  = sqrtf((float)(sum_ay2 / WIN));
    double rms_z  = sqrtf((float)(sum_az2 / WIN));

    /* ---- 2. Kurtosis of Z (4th central moment / variance²) ---- */
    for (int i = 0; i < WIN; i++) {
        double d = buf_z[i] - mean_z;
        sum_az4 += d * d * d * d;
    }
    double var_z = sum_az2 / WIN - mean_z * mean_z;
    float kurtosis_z = (var_z > 1e-10) ?
                       (float)(sum_az4 / WIN) / (float)(var_z * var_z) : 3.0f;

    /* ---- 3. Crest factor X ---- */
    float crest_x = (rms_x > 1e-6f) ? peak_x / (float)rms_x : 1.0f;

    /* ---- 4. Zero crossing rate of Z ---- */
    int zcr_count = 0;
    for (int i = 1; i < WIN; i++) {
        if ((buf_z[i] >= 0.0f && buf_z[i-1] < 0.0f) ||
            (buf_z[i] <  0.0f && buf_z[i-1] >= 0.0f)) {
            zcr_count++;
        }
    }
    float zcr_z = (float)zcr_count / (float)(WIN - 1);

    /* ---- 5. Spectral centroid via Goertzel (Z axis, 16 bins) ---- */
    /* Frequency resolution: Fs/N = 1000/512 ≈ 1.95 Hz per bin     */
    /* Scan bins 1..16 → 1.95..31.25 Hz (motor vibration range)    */
    /* For higher frequencies, increase to 32 bins                  */
    #define GOERTZEL_BINS 32
    float max_energy = 0.0f;
    int   dominant_bin = 1;
    float total_energy_weight = 0.0f;
    float weighted_bin_sum = 0.0f;

    for (int k = 1; k <= GOERTZEL_BINS; k++) {
        float e = goertzel_energy(buf_z, WIN, k);
        if (e < 0) e = 0;
        weighted_bin_sum   += k * e;
        total_energy_weight += e;
        if (e > max_energy) {
            max_energy = e;
            dominant_bin = k;
        }
    }

    /* Centroid = weighted average bin, converted to Hz */
    float freq_resolution = 1000.0f / WIN;  /* Fs / N */
    float spectral_centroid_hz;
    if (total_energy_weight > 1e-10f) {
        spectral_centroid_hz = (weighted_bin_sum / total_energy_weight) * freq_resolution;
    } else {
        spectral_centroid_hz = (float)dominant_bin * freq_resolution;
    }

    /* ---- 6. Pack features [0..9] ---- */
    /* Clamp and normalise all to [0, 1] */
    #define CLAMP01(v, max)  (((v) < 0) ? 0.0f : ((v) > (max) ? 1.0f : (float)(v) / (max)))

    feat[0] = CLAMP01(rms_x,              FEAT_RMS_MAX);
    feat[1] = CLAMP01(rms_y,              FEAT_RMS_MAX);
    feat[2] = CLAMP01(rms_z,              FEAT_RMS_MAX);
    feat[3] = CLAMP01(peak_x,             FEAT_PEAK_MAX);
    feat[4] = CLAMP01(peak_y,             FEAT_PEAK_MAX);
    feat[5] = CLAMP01(peak_z,             FEAT_PEAK_MAX);
    feat[6] = CLAMP01(crest_x,            FEAT_CREST_MAX);
    feat[7] = CLAMP01(kurtosis_z - 3.0f,  FEAT_KURTOSIS_MAX); /* excess kurtosis */
    feat[8] = CLAMP01(spectral_centroid_hz, FEAT_CENTROID_MAX);
    feat[9] = CLAMP01(zcr_z,              FEAT_ZCR_MAX);
}

/* ============================================================
 * Feature statistics helper (for logging)
 * ============================================================ */
void Features_Print_Names(void)
{
    /* CSV header for feature log */
    /* Printed once at startup so log files are self-describing */
    extern void snx_printf(const char *, ...);
    snx_printf("ts_ms,rms_x,rms_y,rms_z,peak_x,peak_y,peak_z,crest_x,kurtosis_z,centroid_z,zcr_z,label,confidence\r\n");
}

/* Diagnostic: print feature vector to UART */
void Features_Print(uint32_t ts, const float *f, int label, float conf)
{
    extern void snx_printf(const char *, ...);
    snx_printf("[FEAT] %u | RMS=%.4f,%.4f,%.4f | PK=%.4f,%.4f,%.4f | CR=%.3f | KU=%.3f | SC=%.3f | ZC=%.3f | L=%d C=%.2f\r\n",
               ts,
               f[0], f[1], f[2],
               f[3], f[4], f[5],
               f[6], f[7], f[8], f[9],
               label, conf);
}
