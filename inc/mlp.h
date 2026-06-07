/**
 * @file    mlp.h
 */
#ifndef MLP_H
#define MLP_H
#include <stdint.h>
#include "snx_config.h"

void  MLP_Init_Xavier(void);
void  MLP_Forward(const float *input, float *hidden, float *pre_act_h, float *output);
void  MLP_Predict(const float *input, float *output);
int   MLP_Classify(const float *input, float *confidence);
void  MLP_Backprop_Sample(const float *input, int true_label,
                          const float *output, const float *hidden,
                          const float *pre_act_h,
                          float lr, float momentum, float l2);
float MLP_Train_Batch(const float (*features)[MLP_INPUT_SIZE],
                      const int *labels, int batch_sz, int epochs);
void  MLP_Flatten_Weights(float *buf);
void  MLP_Load_Weights(const float *buf);
void  MLP_FedAvg(const float peer_weights[][MLP_TOTAL_PARAMS],
                 int n_peers, float local_weight);
int   MLP_Weights_Valid(void);
void  MLP_Print_Stats(void);

/* Exposed for SD persistence */
extern float W1[MLP_HIDDEN_SIZE][MLP_INPUT_SIZE];
extern float b1[MLP_HIDDEN_SIZE];
extern float W2[MLP_OUTPUT_SIZE][MLP_HIDDEN_SIZE];
extern float b2[MLP_OUTPUT_SIZE];

#endif
