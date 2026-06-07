/**
 * @file    supervisor.h
 */
#ifndef SUPERVISOR_H
#define SUPERVISOR_H
#include <stdint.h>

typedef enum {
    STATE_IDLE = 0,
    STATE_COLLECT,
    STATE_CONSENSUS,
    STATE_LABEL_BUFFER,
    STATE_TRAIN,
    STATE_FEDAVG,
    STATE_FALLBACK
} SNX_State_t;

extern volatile uint8_t g_sample_ready;

void        Supervisor_Init(void);
void        Supervisor_Start(void);
void        Supervisor_Tick(void);
SNX_State_t Supervisor_Get_State(void);
int         Supervisor_Get_Label(void);
float       Supervisor_Get_Conf(void);
uint32_t    Supervisor_Window_Count(void);

#endif
