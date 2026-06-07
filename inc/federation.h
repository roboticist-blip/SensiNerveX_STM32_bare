/**
 * @file    federation.h
 */
#ifndef FEDERATION_H
#define FEDERATION_H
#include <stdint.h>
#include "snx_config.h"

typedef struct {
    uint8_t label;
    float   conf;
    uint8_t valid;
} LabelResponse_t;

typedef struct {
    LabelResponse_t responses[FED_MAX_NODES];
    uint32_t query_ts;
    int      response_count;
} ConsensusState_t;

typedef struct __attribute__((packed)) {
    uint8_t  node_id;
    uint32_t uptime_ms;
    uint32_t fed_rounds;
    uint32_t crc_errors;
} StatusPacket_t;

typedef struct {
    uint32_t frames_sent;
    uint32_t frames_received;
    uint32_t crc_errors;
    uint32_t fed_rounds;
    uint8_t  nodes_alive;
} FedStats_t;

/* Forward declaration for dispatcher */
typedef struct RxFrame_t_tag RxFrame_t;

extern ConsensusState_t g_pending_consensus;

void       Fed_Init(void);
void       Fed_Poll(void);
void       Fed_Send_Heartbeat(uint8_t node_state);
void       Fed_Push_Weights(void);
void       Fed_Request_Weights(uint8_t target_node);
void       Fed_Query_Label(const float *feat);
int        Fed_Get_Consensus(const float *local_feat, float *confidence);
int        Fed_Do_FedAvg(void);
int        Fed_Is_Peer_Alive(uint8_t node_id);
int        Fed_Count_Live_Peers(void);
FedStats_t* Fed_Get_Stats(void);

#endif
