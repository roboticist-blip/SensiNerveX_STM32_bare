/**
 * @file    sd_storage.c
 * @brief   SD card interface + FatFS disk I/O + SensiNerveX persistence layer
 *
 * Implements:
 *   1. diskio.c functions required by FatFS (disk_initialize, disk_read,
 *      disk_write, disk_status, disk_ioctl)
 *   2. SD card SPI protocol (CMD0, CMD1/ACMD41, CMD16, CMD17, CMD24)
 *   3. High-level SNX persistence:
 *      - Weight save/load with magic header + CRC-16
 *      - Raw IMU CSV logging (open dataset)
 *      - Feature vector CSV logging
 *      - Training log CSV
 *      - System event log (text)
 *
 * SD Card SPI Protocol:
 *   - Init at 400 kHz, switch to 10 MHz after ACMD41 success
 *   - Supports SDSC (v1), SDHC/SDXC (v2, block addressed)
 *   - Sector size: 512 bytes
 *   - Timeout: generous (SD cards can be slow on first access)
 *
 * FatFS is included as a separate library (chan's FatFS R0.15b).
 * Only diskio interface is implemented here.
 */

#include "sd_storage.h"
#include "spi_driver.h"
#include "stm32f405_regs.h"
#include "snx_config.h"
#include "system_init.h"
#include "uart_driver.h"
#include "mlp.h"
#include "ff.h"       /* FatFS */
#include "diskio.h"   /* FatFS disk I/O */
#include <string.h>

/* ============================================================
 * SD Card SPI Low-level
 * ============================================================ */
#define SD_CMD0     0
#define SD_CMD1     1
#define SD_CMD8     8
#define SD_CMD9     9
#define SD_CMD10    10
#define SD_CMD12    12
#define SD_CMD16    16
#define SD_CMD17    17
#define SD_CMD18    18
#define SD_CMD24    24
#define SD_CMD25    25
#define SD_CMD41    41
#define SD_CMD55    55
#define SD_CMD58    58

#define SD_TYPE_UNKNOWN   0
#define SD_TYPE_MMC       1
#define SD_TYPE_SD1       2
#define SD_TYPE_SD2       3
#define SD_TYPE_SDHC      4

static volatile int  g_sd_type     = SD_TYPE_UNKNOWN;
static volatile int  g_sd_ready    = 0;

/* Send SD command and return R1 response byte */
static uint8_t sd_send_cmd(uint8_t cmd, uint32_t arg)
{
    uint8_t crc = 0xFF;
    if (cmd == SD_CMD0) crc = 0x95;
    if (cmd == SD_CMD8) crc = 0x87;

    /* Deselect, send 8 clocks, reselect */
    SPI1_CS_High();
    SPI1_Send_Dummy();
    SPI1_CS_Low();
    SPI1_Send_Dummy();

    /* Command frame: 0x40|cmd, arg[31:24], arg[23:16], arg[15:8], arg[7:0], crc */
    SPI1_Exchange(0x40 | cmd);
    SPI1_Exchange((arg >> 24) & 0xFF);
    SPI1_Exchange((arg >> 16) & 0xFF);
    SPI1_Exchange((arg >>  8) & 0xFF);
    SPI1_Exchange((arg >>  0) & 0xFF);
    SPI1_Exchange(crc);

    /* Wait for response (max 8 bytes) */
    uint8_t r = 0xFF;
    for (int i = 0; i < 8; i++) {
        r = SPI1_Exchange(0xFF);
        if (!(r & 0x80)) break;
    }
    return r;
}

static uint8_t sd_wait_ready(uint32_t timeout_ms)
{
    extern uint32_t millis(void);
    uint32_t start = millis();
    uint8_t r;
    do {
        r = SPI1_Exchange(0xFF);
    } while (r != 0xFF && (millis() - start) < timeout_ms);
    return r;
}

/* ============================================================
 * SD Card Initialisation
 * ============================================================ */
static int sd_init(void)
{
    SPI1_Init(SPI_SPEED_INIT);    /* 400 kHz */
    delay_ms(10);

    /* Send 80+ clock pulses with CS high to enter SPI mode */
    SPI1_CS_High();
    for (int i = 0; i < 10; i++) SPI1_Send_Dummy();  /* 80 clocks */
    delay_ms(1);

    /* CMD0: reset to SPI mode */
    SPI1_CS_Low();
    uint8_t r = sd_send_cmd(SD_CMD0, 0);
    SPI1_CS_High();
    if (r != 0x01) {
        snx_printf("[SD] CMD0 failed: 0x%02X\r\n", r);
        return -1;
    }

    /* CMD8: check voltage (SDv2 check) */
    SPI1_CS_Low();
    r = sd_send_cmd(SD_CMD8, 0x000001AA);
    if (r == 0x01) {
        /* SDv2 or later – read 32-bit response */
        uint8_t ocr[4];
        for (int i = 0; i < 4; i++) ocr[i] = SPI1_Exchange(0xFF);
        SPI1_CS_High();

        if (ocr[2] == 0x01 && ocr[3] == 0xAA) {
            /* Valid voltage – send ACMD41 with HCS bit */
            uint32_t deadline = millis() + 2000;
            do {
                SPI1_CS_Low();
                sd_send_cmd(SD_CMD55, 0);
                SPI1_CS_High();
                SPI1_CS_Low();
                r = sd_send_cmd(SD_CMD41, 0x40000000);  /* HCS=1 */
                SPI1_CS_High();
                if (millis() > deadline) { snx_println("[SD] ACMD41 timeout"); return -2; }
            } while (r != 0x00);

            /* CMD58: read OCR to check CCS bit (SDHC?) */
            SPI1_CS_Low();
            r = sd_send_cmd(SD_CMD58, 0);
            if (r == 0x00) {
                uint8_t ocr2[4];
                for (int i = 0; i < 4; i++) ocr2[i] = SPI1_Exchange(0xFF);
                g_sd_type = (ocr2[0] & 0x40) ? SD_TYPE_SDHC : SD_TYPE_SD2;
            }
            SPI1_CS_High();
        }
    } else {
        /* SDv1 or MMC */
        SPI1_CS_High();
        /* Try ACMD41 for SDv1 */
        uint32_t deadline = millis() + 2000;
        int is_sd = 1;
        do {
            SPI1_CS_Low();
            sd_send_cmd(SD_CMD55, 0);
            SPI1_CS_High();
            SPI1_CS_Low();
            r = sd_send_cmd(SD_CMD41, 0);
            SPI1_CS_High();
            if (r == 0xFF) { is_sd = 0; break; }
            if (millis() > deadline) is_sd = 0;
        } while (r != 0x00 && is_sd);

        if (is_sd) {
            g_sd_type = SD_TYPE_SD1;
        } else {
            /* Try CMD1 for MMC */
            deadline = millis() + 2000;
            do {
                SPI1_CS_Low();
                r = sd_send_cmd(SD_CMD1, 0);
                SPI1_CS_High();
                if (millis() > deadline) { snx_println("[SD] MMC init timeout"); return -3; }
            } while (r != 0x00);
            g_sd_type = SD_TYPE_MMC;
        }

        /* CMD16: set 512-byte block size for non-SDHC */
        SPI1_CS_Low();
        r = sd_send_cmd(SD_CMD16, 512);
        SPI1_CS_High();
        if (r != 0x00) { snx_println("[SD] CMD16 failed"); return -4; }
    }

    /* Switch to fast SPI */
    SPI1_Set_Speed(SPI_SPEED_FAST);
    g_sd_ready = 1;
    snx_printf("[SD] Init OK. Type=%d (4=SDHC)\r\n", g_sd_type);
    return 0;
}

/* ============================================================
 * FatFS diskio interface
 * ============================================================ */

/* Drive 0 = SD card */
DSTATUS disk_initialize(BYTE pdrv)
{
    if (pdrv != 0) return STA_NOINIT;
    if (sd_init() != 0) return STA_NOINIT;
    return 0;
}

DSTATUS disk_status(BYTE pdrv)
{
    if (pdrv != 0) return STA_NOINIT;
    return g_sd_ready ? 0 : STA_NOINIT;
}

DRESULT disk_read(BYTE pdrv, BYTE *buff, LBA_t sector, UINT count)
{
    if (pdrv != 0 || !g_sd_ready) return RES_NOTRDY;

    /* SDHC uses block address; SDSC uses byte address */
    if (g_sd_type != SD_TYPE_SDHC) sector <<= 9;

    for (UINT i = 0; i < count; i++) {
        SPI1_CS_Low();
        uint8_t r = sd_send_cmd(SD_CMD17, sector + (g_sd_type != SD_TYPE_SDHC ? 0 : i));
        if (r != 0x00) { SPI1_CS_High(); return RES_ERROR; }

        /* Wait for data token 0xFE */
        uint32_t t = millis() + 500;
        uint8_t tok;
        do { tok = SPI1_Exchange(0xFF); } while (tok == 0xFF && millis() < t);
        if (tok != 0xFE) { SPI1_CS_High(); return RES_ERROR; }

        /* Read 512 bytes */
        SPI1_Read_Buf(buff + i * 512, 512);

        /* Discard 2 CRC bytes */
        SPI1_Exchange(0xFF);
        SPI1_Exchange(0xFF);

        SPI1_CS_High();
        SPI1_Send_Dummy();

        if (g_sd_type != SD_TYPE_SDHC) sector += 512;
    }
    return RES_OK;
}

DRESULT disk_write(BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count)
{
    if (pdrv != 0 || !g_sd_ready) return RES_NOTRDY;
    if (g_sd_type != SD_TYPE_SDHC) sector <<= 9;

    for (UINT i = 0; i < count; i++) {
        SPI1_CS_Low();
        uint8_t r = sd_send_cmd(SD_CMD24, sector + (g_sd_type != SD_TYPE_SDHC ? 0 : i));
        if (r != 0x00) { SPI1_CS_High(); return RES_ERROR; }

        /* Send data token */
        SPI1_Exchange(0xFE);

        /* Send 512 bytes */
        SPI1_Write_Buf(buff + i * 512, 512);

        /* Send dummy CRC */
        SPI1_Exchange(0xFF);
        SPI1_Exchange(0xFF);

        /* Data response token */
        uint8_t resp = SPI1_Exchange(0xFF) & 0x1F;
        if (resp != 0x05) { SPI1_CS_High(); return RES_ERROR; }

        /* Wait until not busy */
        if (sd_wait_ready(500) != 0xFF)
        {
           SPI1_CS_High();
           return RES_ERROR;
        }

        SPI1_CS_High();
        SPI1_Send_Dummy();

        if (g_sd_type != SD_TYPE_SDHC) sector += 512;
    }
    return RES_OK;
}

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff)
{
    if (pdrv != 0) return RES_PARERR;
    switch (cmd) {
        case CTRL_SYNC:   return RES_OK;
        case GET_SECTOR_SIZE: *(WORD*)buff = 512; return RES_OK;
        case GET_BLOCK_SIZE:  *(DWORD*)buff = 1;  return RES_OK;
        case GET_SECTOR_COUNT: *(DWORD*)buff = 62521344;  return RES_OK;
        default: return RES_PARERR;
    }
}

/* FatFS timestamp (no RTC – use 0) */
DWORD get_fattime(void) { return 0; }

/* ============================================================
 * FatFS volume + directory setup
 * ============================================================ */
static FATFS g_fatfs;
static int   g_fs_mounted = 0;

int Storage_Init(void)
{
    FRESULT fr = f_mount(&g_fatfs, "0:", 1);
    if (fr != FR_OK) {
        snx_printf("[SD] f_mount failed: %d – formatting...\r\n", fr);
        BYTE work[512];
        fr = f_mkfs("0:", 0, work, sizeof(work));
        if (fr != FR_OK) {
            snx_printf("[SD] f_mkfs failed: %d\r\n", fr);
            return -1;
        }
        fr = f_mount(&g_fatfs, "0:", 1);
        if (fr != FR_OK) return -2;
        snx_println("[SD] FAT volume formatted OK");
    }

    /* Create /snx directory */
    f_mkdir("0:/snx");

    g_fs_mounted = 1;
    snx_println("[SD] Storage ready. Directory /snx created.");

    /* Write CSV headers if files are new */
    Storage_Write_Headers();
    return 0;
}

/* Write CSV column headers to fresh files */
void Storage_Write_Headers(void)
{
    FIL fil;
    UINT bw;
    /* Raw IMU log */
    if (f_open(&fil, SNX_FILE_RAW_DATA, FA_WRITE | FA_OPEN_APPEND) == FR_OK) {
        if (f_size(&fil) == 0) {
            const char *hdr = "ts_ms,ax_raw,ay_raw,az_raw,gx_raw,gy_raw,gz_raw,temp_raw\r\n";
            f_write(&fil, hdr, strlen(hdr), &bw);
        }
        f_sync(&fil);
        f_close(&fil);
    }
    /* Feature log */
    if (f_open(&fil, SNX_FILE_FEATURES, FA_WRITE | FA_OPEN_APPEND) == FR_OK) {
        if (f_size(&fil) == 0) {
            const char *hdr = "ts_ms,rms_x,rms_y,rms_z,peak_x,peak_y,peak_z,crest_x,kurtosis_z,centroid_z,zcr_z,label,confidence\r\n";
            f_write(&fil, hdr, strlen(hdr), &bw);
        }
        f_sync(&fil);
        f_close(&fil);
    }
    /* Training log */
    if (f_open(&fil, SNX_FILE_TRAINING_LOG, FA_WRITE | FA_OPEN_APPEND) == FR_OK) {
        if (f_size(&fil) == 0) {
            const char *hdr = "ts_ms,epoch,loss,accuracy,duration_us,node_id\r\n";
            f_write(&fil, hdr, strlen(hdr), &bw);
        }
        f_sync(&fil);
        f_close(&fil);
    }
}

/* ============================================================
 * CRC-16/CCITT (polynomial 0x1021, init 0xFFFF)
 * ============================================================ */
static uint16_t crc16_ccitt(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : (crc << 1);
        }
    }
    return crc;
}

/* ============================================================
 * Weight save / load with header + CRC
 *
 * File format (total: 16 + 908 = 924 bytes):
 *   Offset 0:  uint32_t magic    (0x534E5832 = "SNX2")
 *   Offset 4:  uint16_t version  (0x0200)
 *   Offset 6:  uint16_t node_id
 *   Offset 8:  uint32_t timestamp_ms
 *   Offset 12: uint16_t payload_len (908)
 *   Offset 14: uint16_t header_crc  (CRC of bytes 0..13)
 *   Offset 16: float[227] weights   (908 bytes)
 *   Offset 924: uint16_t weight_crc (CRC of weights)
 * ============================================================ */
typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint16_t version;
    uint16_t node_id;
    uint32_t timestamp_ms;
    uint16_t payload_len;
    uint16_t header_crc;
} WeightFileHeader_t;

int Storage_Save_Weights(void)
{
    if (!g_fs_mounted) return -1;

    float flat[MLP_TOTAL_PARAMS];
    MLP_Flatten_Weights(flat);

    WeightFileHeader_t hdr = {
        .magic       = SNX_WEIGHT_MAGIC,
        .version     = SNX_WEIGHT_VERSION,
        .node_id     = SNX_NODE_ID,
        .timestamp_ms = millis(),
        .payload_len = sizeof(flat),
        .header_crc  = 0
    };
    hdr.header_crc = crc16_ccitt((uint8_t*)&hdr, sizeof(hdr) - 2);

    uint16_t weight_crc = crc16_ccitt((uint8_t*)flat, sizeof(flat));

    FIL fil;
    UINT bw;
    /* Write to temp file first, then rename for atomicity */
    FRESULT fr = f_open(&fil, "0:/snx/weights.tmp", FA_WRITE | FA_CREATE_ALWAYS);
    if (fr != FR_OK) return -2;

    f_write(&fil, &hdr,         sizeof(hdr),  &bw);
    f_write(&fil, flat,         sizeof(flat),  &bw);
    f_write(&fil, &weight_crc,  sizeof(uint16_t), &bw);
    f_sync(&fil);
    f_close(&fil);

    f_unlink(SNX_FILE_WEIGHTS);
    fr = f_rename("0:/snx/weights.tmp", SNX_FILE_WEIGHTS);
    if (fr != FR_OK) return -3;

    snx_printf("[SD] Weights saved: %u params, CRC=0x%04X\r\n",
               MLP_TOTAL_PARAMS, weight_crc);
    return 0;
}

int Storage_Load_Weights(void)
{
    if (!g_fs_mounted) return -1;

    FIL fil;
    UINT br;
    FRESULT fr = f_open(&fil, SNX_FILE_WEIGHTS, FA_READ);
    if (fr != FR_OK) { snx_println("[SD] No weight file found"); return -2; }

    WeightFileHeader_t hdr;
    f_read(&fil, &hdr, sizeof(hdr), &br);

    /* Validate magic */
    if (hdr.magic != SNX_WEIGHT_MAGIC) {
        snx_printf("[SD] Bad magic: 0x%08X\r\n", hdr.magic);
        f_sync(&fil);
        f_close(&fil); return -3;
    }

    /* Validate header CRC */
    uint16_t computed_hdr_crc = crc16_ccitt((uint8_t*)&hdr, sizeof(hdr) - 2);
    if (computed_hdr_crc != hdr.header_crc) {
        snx_println("[SD] Header CRC mismatch!");
        f_sync(&fil);
        f_close(&fil); return -4;
    }

    /* Load weights */
    float flat[MLP_TOTAL_PARAMS];
    f_read(&fil, flat, sizeof(flat), &br);

    /* Validate weight CRC */
    uint16_t stored_crc = 0;
    f_read(&fil, &stored_crc, sizeof(uint16_t), &br);
    f_sync(&fil);
    f_close(&fil);

    uint16_t computed_crc = crc16_ccitt((uint8_t*)flat, sizeof(flat));
    if (computed_crc != stored_crc) {
        snx_printf("[SD] Weight CRC mismatch: stored=0x%04X computed=0x%04X\r\n",
                   stored_crc, computed_crc);
        return -5;
    }

    MLP_Load_Weights(flat);
    snx_printf("[SD] Weights loaded: v%04X node=%d ts=%u CRC=0x%04X\r\n",
               hdr.version, hdr.node_id, hdr.timestamp_ms, stored_crc);
    return 0;
}

/* ============================================================
 * Raw IMU data CSV append (for open dataset collection)
 * Called at 1 kHz – uses buffered writes every N samples
 * ============================================================ */
#define RAW_LOG_FLUSH_N   100   /* flush every 100 samples = 100ms */

static char   g_raw_buf[RAW_LOG_FLUSH_N * 64]; /* ~6.4 KB buffer */
static int    g_raw_buf_pos  = 0;
static uint32_t g_raw_count = 0;

void Storage_Log_RawIMU(uint32_t ts_ms,
                        int16_t ax, int16_t ay, int16_t az,
                        int16_t gx, int16_t gy, int16_t gz,
                        int16_t temp)
{
    if (!g_fs_mounted) return;

    /* Format line into buffer */
    int n = 0;
    char line[64];
    /* Simple itoa to avoid printf overhead in 1kHz path */
    #define APPEND_INT(v) do { \
        char tmp[8]; int neg=(v)<0; uint32_t uv=neg?-(v):(v); \
        int ti=0; if(!uv){tmp[ti++]='0';} \
        while(uv){tmp[ti++]='0'+uv%10;uv/=10;} \
        if(neg) line[n++]='-'; \
        while(ti--) line[n++]=tmp[ti]; \
    } while(0)

    APPEND_INT(ts_ms);  line[n++]=',';
    APPEND_INT(ax);     line[n++]=',';
    APPEND_INT(ay);     line[n++]=',';
    APPEND_INT(az);     line[n++]=',';
    APPEND_INT(gx);     line[n++]=',';
    APPEND_INT(gy);     line[n++]=',';
    APPEND_INT(gz);     line[n++]=',';
    APPEND_INT(temp);
    line[n++]='\r'; line[n++]='\n'; line[n]='\0';

    /* Copy to buffer */
    if (g_raw_buf_pos + n < (int)sizeof(g_raw_buf)) {
        memcpy(g_raw_buf + g_raw_buf_pos, line, n);
        g_raw_buf_pos += n;
    }
    g_raw_count++;

    /* Flush to SD every RAW_LOG_FLUSH_N samples */
    if (g_raw_count % RAW_LOG_FLUSH_N == 0) {
        FIL fil;
        UINT bw;
        if (f_open(&fil, SNX_FILE_RAW_DATA, FA_WRITE | FA_OPEN_APPEND) == FR_OK) {
            f_write(&fil, g_raw_buf, g_raw_buf_pos, &bw);
            f_sync(&fil);
            f_close(&fil);
        }
        g_raw_buf_pos = 0;
    }
}

/* ============================================================
 * Feature vector CSV log
 * ============================================================ */
void Storage_Log_Features(uint32_t ts_ms, const float *feat, int label, float conf)
{
    if (!g_fs_mounted) return;

    char line[256];
    int n = 0;
    /* Minimal float formatter: 4 decimal places */
    extern int float_to_str(float, char*, int);   /* from uart_driver.c */

    
    /* Manually build CSV for speed */
    snx_printf("[SDLOG-FEAT] %u,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%d,%.4f\r\n",
               ts_ms,
               feat[0],feat[1],feat[2],feat[3],feat[4],
               feat[5],feat[6],feat[7],feat[8],feat[9],
               label, conf);

    /* Build actual line for SD */
    /* Use a simple sprintf-equivalent approach */
    /* (snx_printf only outputs to UART; we write separately to SD) */
    FIL fil;
    UINT bw;
    if (f_open(&fil, SNX_FILE_FEATURES, FA_WRITE | FA_OPEN_APPEND) == FR_OK) {
        /* Feature values as fixed-point 4dp */
        char tmp[256];
        int pos = 0;
        /* timestamp */
        pos += (int)strlen(tmp); /* reset */
        /* Use a simple numeric format buffer */
        uint32_t ts_v = ts_ms;
        char ts_str[12]; int ti=0;
        uint32_t tv=ts_v;
        if(!tv){ts_str[ti++]='0';} else while(tv){ts_str[ti++]='0'+tv%10;tv/=10;}
        for(int x=ti-1;x>=0;x--) tmp[pos++]=ts_str[x];
        /* features: loop */
        for(int fi=0;fi<10;fi++){
            tmp[pos++]=',';
            int neg=(feat[fi]<0.0f); float fv=neg?-feat[fi]:feat[fi];
            if(neg) tmp[pos++]='-';
            int int_part=(int)fv;
            float frac=fv-(float)int_part;
            int ip_len=0;
            char ip_str[8]; int ipi=0;
            if(!int_part){ip_str[ipi++]='0';} else {int iv=int_part; while(iv){ip_str[ipi++]='0'+iv%10;iv/=10;}}
            for(int x=ipi-1;x>=0;x--) tmp[pos++]=ip_str[x];
            tmp[pos++]='.';
            for(int d=0;d<4;d++){frac*=10;int digit=(int)frac;tmp[pos++]='0'+digit;frac-=digit;}
        }
        /* label */
        tmp[pos++]=','; tmp[pos++]='0'+label;
        /* confidence */
        tmp[pos++]=',';
        float cv=conf; int ci=(int)cv; float cfrac=cv-(float)ci;
        tmp[pos++]='0'+ci; tmp[pos++]='.';
        for(int d=0;d<4;d++){cfrac*=10;int digit=(int)cfrac;tmp[pos++]='0'+digit;cfrac-=digit;}
        tmp[pos++]='\r'; tmp[pos++]='\n';
        f_write(&fil, tmp, pos, &bw);
        f_sync(&fil);
        f_close(&fil);
    }
    (void)n; (void)line;
}

/* ============================================================
 * Training event log
 * ============================================================ */
void Storage_Log_Training(uint32_t ts_ms, uint32_t epoch,
                          float loss, float acc, uint32_t dur_us)
{
    if (!g_fs_mounted) return;
    FIL fil; UINT bw;
    if (f_open(&fil, SNX_FILE_TRAINING_LOG, FA_WRITE | FA_OPEN_APPEND) != FR_OK) return;

    char buf[128];
    int n=0;
    /* ts_ms */
    { uint32_t v=ts_ms; char s[12]; int i=0; if(!v){s[i++]='0';} else while(v){s[i++]='0'+v%10;v/=10;} for(int x=i-1;x>=0;x--) buf[n++]=s[x]; }
    buf[n++]=',';
    /* epoch */
    { uint32_t v=epoch; char s[12]; int i=0; if(!v){s[i++]='0';} else while(v){s[i++]='0'+v%10;v/=10;} for(int x=i-1;x>=0;x--) buf[n++]=s[x]; }
    buf[n++]=',';
    /* loss 6dp */
    { float f=loss; if(f<0){buf[n++]='-';f=-f;} int ip=(int)f; float fp=f-ip;
      char s[8]; int i=0; if(!ip){s[i++]='0';} else {int v=ip; while(v){s[i++]='0'+v%10;v/=10;}} for(int x=i-1;x>=0;x--) buf[n++]=s[x];
      buf[n++]='.'; for(int d=0;d<6;d++){fp*=10;int d2=(int)fp;buf[n++]='0'+d2;fp-=d2;} }
    buf[n++]=',';
    /* acc 4dp */
    { float f=acc; int ip=(int)f; float fp=f-ip;
      char s[8]; int i=0; if(!ip){s[i++]='0';} else {int v=ip; while(v){s[i++]='0'+v%10;v/=10;}} for(int x=i-1;x>=0;x--) buf[n++]=s[x];
      buf[n++]='.'; for(int d=0;d<4;d++){fp*=10;int d2=(int)fp;buf[n++]='0'+d2;fp-=d2;} }
    buf[n++]=',';
    /* dur_us */
    { uint32_t v=dur_us; char s[12]; int i=0; if(!v){s[i++]='0';} else while(v){s[i++]='0'+v%10;v/=10;} for(int x=i-1;x>=0;x--) buf[n++]=s[x]; }
    buf[n++]=','; buf[n++]='0'+(SNX_NODE_ID & 0x0F);
    buf[n++]='\r'; buf[n++]='\n';
    f_write(&fil, buf, n, &bw);
    f_sync(&fil);
    f_close(&fil);
}

/* ============================================================
 * System event log (append text lines)
 * ============================================================ */
void Storage_Log_Event(const char *msg)
{
    if (!g_fs_mounted) return;
    FIL fil; UINT bw;
    if (f_open(&fil, SNX_FILE_SYSTEM_LOG, FA_WRITE | FA_OPEN_APPEND) != FR_OK) return;
    uint32_t ts = millis();
    char ts_str[16];
    int ti=0; uint32_t tv=ts;
    if(!tv){ts_str[ti++]='0';} else while(tv){ts_str[ti++]='0'+tv%10;tv/=10;}
    char buf[16]; int bi=0;
    for(int x=ti-1;x>=0;x--) buf[bi++]=ts_str[x];
    buf[bi++]=' '; buf[bi]='\0';
    f_write(&fil, buf, bi, &bw);
    f_write(&fil, msg, strlen(msg), &bw);
    f_write(&fil, "\r\n", 2, &bw);
    f_sync(&fil);
    f_close(&fil);
    FRESULT fr = f_open(&fil, SNX_FILE_SYSTEM_LOG, FA_WRITE | FA_OPEN_APPEND);
    snx_printf("open=%d\r\n", fr);
}

/* ============================================================
 * Storage health check
 * ============================================================ */
int Storage_Is_Ready(void) { return g_fs_mounted; }

DWORD Storage_Free_KB(void)
{
    FATFS *fs;
    DWORD  fre_clust;
    if (f_getfree("0:", &fre_clust, &fs) != FR_OK) return 0;
    return (DWORD)(fre_clust * fs->csize / 2);  /* in KB (512-byte sectors / 2) */
}
