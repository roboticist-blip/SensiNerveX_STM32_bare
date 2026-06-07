/**
 * @file    features.h
 */
#ifndef FEATURES_H
#define FEATURES_H
#include <stdint.h>

void Features_Extract(const float *buf_x, const float *buf_y, const float *buf_z,
                      int WIN, float *feat);
void Features_Print_Names(void);
void Features_Print(uint32_t ts, const float *f, int label, float conf);

#endif
