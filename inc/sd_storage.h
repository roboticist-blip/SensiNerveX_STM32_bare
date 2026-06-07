/**
 * @file    sd_storage.h
 */
#ifndef SD_STORAGE_H
#define SD_STORAGE_H
#include <stdint.h>

int    Storage_Init(void);
void   Storage_Write_Headers(void);
int    Storage_Save_Weights(void);
int    Storage_Load_Weights(void);
void   Storage_Log_RawIMU(uint32_t ts_ms,
                          int16_t ax, int16_t ay, int16_t az,
                          int16_t gx, int16_t gy, int16_t gz, int16_t temp);
void   Storage_Log_Features(uint32_t ts_ms, const float *feat, int label, float conf);
void   Storage_Log_Training(uint32_t ts_ms, uint32_t epoch,
                            float loss, float acc, uint32_t dur_us);
void   Storage_Log_Event(const char *msg);
int    Storage_Is_Ready(void);
uint32_t Storage_Free_KB(void);

#endif
