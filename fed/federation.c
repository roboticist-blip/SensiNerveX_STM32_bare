/**
 * @file    federation.c
 * @brief   Federated Learning protocol over UART3 – SensiNerveX v2.0
 *
 * Replaces LoRa with UART3 (PB10/PB11) for federation.
 * Uses a compact binary framing protocol with CRC-16 integrity.
 *
 * Frame structure (variable length):
 * ┌────────┬──────┬──────┬──────┬──────────┬─────────┬──────┐
 * │ MAGIC  │ CMD  │FROM  │  TO  │ LEN (2B) │PAYLOAD  │CRC   │
 * │ 4 bytes│ 1B   │ 1B   │  1B  │  uint16  │ N bytes │ 2B   │
 * └────────┴──────┴──────┴──────┴──────────┴─────────┴──────┘
 * Total overhead: 4+1+1+1+2+2 = 11 bytes
 *
 * Commands:
 *   FED_CMD_WEIGHT_PUSH (0x01): payload = float[227] = 908 bytes
 *   FED_CMD_WEIGHT_REQ  (0x02): payload = empty
 *   FED_CMD_WEIGHT_ACK  (0x03): payload = uint8_t status
 *   FED_CMD_HEARTBEAT   (0x04): payload = uint8_t node_state
 *   FED_CMD_LABEL_QUERY (0x05): payload = float[10] feature vector
 *   FED_CMD_LABEL_RESP  (0x06): payload = uint8_t label, float confidence
 *   FED_CMD_STATUS_REQ  (0x07): payload = empty
 *   FED_CMD_STATUS_RESP (0x08): payload = StatusPacket_t
 *
 * Wiring (RS-485 bus or direct UART cross):
 *   Node1.PB10(TX) → Node2.PB11(RX) → Node3.PB11(RX)  (chained)
 *   Node1.PB11(RX) ← Node2.PB10(TX) ← Node3.PB10(TX)  (return)
 *   For 3-node star: use RS-485 transceiver (e.g. MAX485) on each node.
 *
 * Broadcast address: 0xFF (all nodes receive)
 * Node address: SNX_NODE_ID (0x01, 0x02, 0x03)
 */

#include "federation.h"
#include "uart_driver.h"
#include "mlp.h"
#include "snx_config.h"
#include "system_init.h"
#include "sd_storage.h"
#include <string.h>

/* ============================================================
 * CRC-16/CCITT
 * ============================================================ */
static uint16_t crc16(const uint8_t *data, uint16_t len)
{
    uint16_t crc = 0xFFFF;
    for (uint16_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (int b = 0; b < 8; b++)
            crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : (crc << 1);
    }
    return crc;
}

/* ============================================================
 * Frame TX
 * ============================================================ */
static void fed_send_frame(uint8_t cmd, uint8_t to,
                           const uint8_t *payload, uint16_t len)
{
    /* Header */
    uint8_t hdr[9];
    hdr[0] = (FED_FRAME_MAGIC >> 24) & 0xFF;
    hdr[1] = (FED_FRAME_MAGIC >> 16) & 0xFF;
    hdr[2] = (FED_FRAME_MAGIC >>  8) & 0xFF;
    hdr[3] = (FED_FRAME_MAGIC >>  0) & 0xFF;
    hdr[4] = cmd;
    hdr[5] = SNX_NODE_ID;
    hdr[6] = to;
    hdr[7] = (len >> 8) & 0xFF;
    hdr[8] = (len >> 0) & 0xFF;

    UART3_Write_Bin(hdr, 9);
    if (len > 0) UART3_Write_Bin(payload, len);

    /* CRC covers cmd+from+to+len+payload */
    uint16_t crc = crc16(hdr + 4, 5);
    if (len > 0) {
        /* Extend CRC over payload */
        /* Re-compute incrementally */
        crc = 0xFFFF;
        for (int i = 4; i < 9; i++) {
            crc ^= (uint16_t)hdr[i] << 8;
            for (int b = 0; b < 8; b++)
                crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : (crc << 1);
        }
        for (uint16_t i = 0; i < len; i++) {
            crc ^= (uint16_t)payload[i] << 8;
            for (int b = 0; b < 8; b++)
                crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : (crc << 1);
        }
    }
    uint8_t crc_bytes[2] = { (crc >> 8) & 0xFF, crc & 0xFF };
    UART3_Write_Bin(crc_bytes, 2);
}

/* ============================================================
 * Frame RX state machine
 * ============================================================ */
typedef enum {
    RX_WAIT_MAGIC0=0, RX_WAIT_MAGIC1, RX_WAIT_MAGIC2, RX_WAIT_MAGIC3,
    RX_CMD, RX_FROM, RX_TO, RX_LEN_H, RX_LEN_L,
    RX_PAYLOAD, RX_CRC_H, RX_CRC_L
} RxState_t;

#define FED_MAX_PAYLOAD   1024   /* weight push = 908 bytes */

struct RxFrame_t_tag {
    RxState_t state;
    uint8_t   cmd;
    uint8_t   from;
    uint8_t   to;
    uint16_t  len;
    uint16_t  rx_count;
    uint8_t   payload[FED_MAX_PAYLOAD];
    uint8_t   crc_h;
    uint16_t  frame_crc;   /* running CRC over cmd+from+to+len+payload */
};

static RxFrame_t g_rx;
static uint8_t   g_rx_init = 0;
static void fed_dispatch(const RxFrame_t *frame);

/* Received peer weights storage */
static float  g_peer_weights[FED_MAX_NODES][MLP_TOTAL_PARAMS];
static uint8_t g_peer_received[FED_MAX_NODES] = {0};
static int     g_peer_count = 0;

/* Last heartbeat timestamps */
static uint32_t g_last_heartbeat[FED_MAX_NODES + 1] = {0};

/* Federation stats */
static FedStats_t g_stats = {0};

/* ============================================================
 * Process one received byte through the state machine
 * ============================================================ */
static void fed_process_byte(uint8_t byte)
{
    static const uint8_t MAGIC[4] = {
        (FED_FRAME_MAGIC >> 24) & 0xFF,
        (FED_FRAME_MAGIC >> 16) & 0xFF,
        (FED_FRAME_MAGIC >>  8) & 0xFF,
        (FED_FRAME_MAGIC >>  0) & 0xFF
    };

    if (!g_rx_init) { memset(&g_rx, 0, sizeof(g_rx)); g_rx_init=1; }

    switch (g_rx.state) {
        case RX_WAIT_MAGIC0: if (byte==MAGIC[0]) g_rx.state=RX_WAIT_MAGIC1; break;
        case RX_WAIT_MAGIC1: g_rx.state=(byte==MAGIC[1])?RX_WAIT_MAGIC2:RX_WAIT_MAGIC0; break;
        case RX_WAIT_MAGIC2: g_rx.state=(byte==MAGIC[2])?RX_WAIT_MAGIC3:RX_WAIT_MAGIC0; break;
        case RX_WAIT_MAGIC3: g_rx.state=(byte==MAGIC[3])?RX_CMD:RX_WAIT_MAGIC0; break;

        case RX_CMD:
            g_rx.cmd      = byte;
            g_rx.frame_crc = 0xFFFF;
            /* Start CRC from cmd byte */
            g_rx.frame_crc ^= (uint16_t)byte << 8;
            for (int b=0;b<8;b++) g_rx.frame_crc=(g_rx.frame_crc&0x8000)?(g_rx.frame_crc<<1)^0x1021:(g_rx.frame_crc<<1);
            g_rx.state    = RX_FROM;
            break;

        case RX_FROM:
            g_rx.from = byte;
            g_rx.frame_crc ^= (uint16_t)byte << 8;
            for (int b=0;b<8;b++) g_rx.frame_crc=(g_rx.frame_crc&0x8000)?(g_rx.frame_crc<<1)^0x1021:(g_rx.frame_crc<<1);
            g_rx.state = RX_TO;
            break;

        case RX_TO:
            g_rx.to = byte;
            g_rx.frame_crc ^= (uint16_t)byte << 8;
            for (int b=0;b<8;b++) g_rx.frame_crc=(g_rx.frame_crc&0x8000)?(g_rx.frame_crc<<1)^0x1021:(g_rx.frame_crc<<1);
            /* Filter: accept broadcast (0xFF) or our node ID */
            if (g_rx.to != 0xFF && g_rx.to != SNX_NODE_ID) {
                g_rx.state = RX_WAIT_MAGIC0; break;
            }
            g_rx.state = RX_LEN_H;
            break;

        case RX_LEN_H:
            g_rx.len = (uint16_t)byte << 8;
            g_rx.frame_crc ^= (uint16_t)byte << 8;
            for (int b=0;b<8;b++) g_rx.frame_crc=(g_rx.frame_crc&0x8000)?(g_rx.frame_crc<<1)^0x1021:(g_rx.frame_crc<<1);
            g_rx.state = RX_LEN_L;
            break;

        case RX_LEN_L:
            g_rx.len  |= byte;
            g_rx.frame_crc ^= (uint16_t)byte << 8;
            for (int b=0;b<8;b++) g_rx.frame_crc=(g_rx.frame_crc&0x8000)?(g_rx.frame_crc<<1)^0x1021:(g_rx.frame_crc<<1);
            g_rx.rx_count = 0;
            g_rx.state = (g_rx.len > 0 && g_rx.len <= FED_MAX_PAYLOAD) ? RX_PAYLOAD : RX_CRC_H;
            if (g_rx.len == 0) g_rx.state = RX_CRC_H;
            break;

        case RX_PAYLOAD:
            if (g_rx.rx_count < FED_MAX_PAYLOAD) {
                g_rx.payload[g_rx.rx_count] = byte;
                g_rx.frame_crc ^= (uint16_t)byte << 8;
                for (int b=0;b<8;b++) g_rx.frame_crc=(g_rx.frame_crc&0x8000)?(g_rx.frame_crc<<1)^0x1021:(g_rx.frame_crc<<1);
            }
            g_rx.rx_count++;
            if (g_rx.rx_count >= g_rx.len) g_rx.state = RX_CRC_H;
            break;

        case RX_CRC_H:
            g_rx.crc_h = byte;
            g_rx.state = RX_CRC_L;
            break;

        case RX_CRC_L: {
            uint16_t received_crc = ((uint16_t)g_rx.crc_h << 8) | byte;
            g_rx.state = RX_WAIT_MAGIC0;

            if (received_crc != g_rx.frame_crc) {
                g_stats.crc_errors++;
                snx_printf("[FED] CRC error from node 0x%02X\r\n", g_rx.from);
                break;
            }
            g_stats.frames_received++;

            /* Dispatch command */
            fed_dispatch(&g_rx);
            break;
        }
    }
}

/* ============================================================
 * Command dispatcher
 * ============================================================ */
static void fed_dispatch(const RxFrame_t *frame)
{
    uint8_t from = frame->from;
    uint8_t node_idx = (from >= 1 && from <= FED_MAX_NODES) ? from - 1 : 0;

    switch (frame->cmd) {

        case FED_CMD_HEARTBEAT:
            g_last_heartbeat[from] = millis();
            g_stats.nodes_alive |= (1 << node_idx);
            if (SNX_DEBUG_VERBOSE >= 2) {
                snx_printf("[FED] HB from node 0x%02X state=%d\r\n",
                           from, frame->payload[0]);
            }
            break;

        case FED_CMD_WEIGHT_REQ: {
            /* Peer is requesting our weights – send them */
            float flat[MLP_TOTAL_PARAMS];
            MLP_Flatten_Weights(flat);
            uint8_t ack = 0x00;
            snx_printf("[FED] Weight REQ from 0x%02X – sending %u params\r\n",
                       from, MLP_TOTAL_PARAMS);
            fed_send_frame(FED_CMD_WEIGHT_PUSH, from,
                           (uint8_t*)flat, MLP_TOTAL_PARAMS * sizeof(float));
            UART_Print_FedEvent("WEIGHT_PUSH_SENT", from, millis());
            (void)ack;
            break;
        }

        case FED_CMD_WEIGHT_PUSH: {
            /* Received peer weights */
            if (frame->len != MLP_TOTAL_PARAMS * sizeof(float)) {
                snx_printf("[FED] WEIGHT_PUSH bad len: %u\r\n", frame->len);
                break;
            }
            memcpy(g_peer_weights[node_idx], frame->payload,
                   MLP_TOTAL_PARAMS * sizeof(float));
            g_peer_received[node_idx] = 1;
            g_peer_count++;
            g_stats.fed_rounds++;
            snx_printf("[FED] Received weights from node 0x%02X (%d peers total)\r\n",
                       from, g_peer_count);
            UART_Print_FedEvent("WEIGHT_RECV", from, millis());

            /* Send ACK */
            uint8_t ack = 0x00;
            fed_send_frame(FED_CMD_WEIGHT_ACK, from, &ack, 1);
            break;
        }

        case FED_CMD_WEIGHT_ACK:
            snx_printf("[FED] ACK from 0x%02X status=%d\r\n",
                       from, frame->payload[0]);
            break;

        case FED_CMD_LABEL_QUERY: {
            /* Peer wants consensus label for a feature vector */
            if (frame->len != MLP_INPUT_SIZE * sizeof(float)) break;
            float feat[MLP_INPUT_SIZE];
            memcpy(feat, frame->payload, sizeof(feat));

            float conf = 0.0f;
            int   label = MLP_Classify(feat, &conf);

            /* Response: [uint8_t label][float confidence] = 5 bytes */
            uint8_t resp[5];
            resp[0] = (uint8_t)label;
            memcpy(resp + 1, &conf, sizeof(float));
            fed_send_frame(FED_CMD_LABEL_RESP, from, resp, 5);
            snx_printf("[FED] Label query from 0x%02X → label=%d conf=%.3f\r\n",
                       from, label, conf);
            break;
        }

        case FED_CMD_LABEL_RESP: {
            /* Received consensus label from peer */
            if (frame->len < 5) break;
            uint8_t label = frame->payload[0];
            float   conf;
            memcpy(&conf, frame->payload + 1, sizeof(float));
            snx_printf("[FED] Label RESP from 0x%02X: label=%d conf=%.3f\r\n",
                       from, label, conf);
            /* Store for consensus aggregation */
            g_pending_consensus.responses[node_idx].label = label;
            g_pending_consensus.responses[node_idx].conf  = conf;
            g_pending_consensus.responses[node_idx].valid = 1;
            g_pending_consensus.response_count++;
            break;
        }

        case FED_CMD_STATUS_REQ: {
            /* Send status response */
            StatusPacket_t st = {
                .node_id    = SNX_NODE_ID,
                .uptime_ms  = millis(),
                .fed_rounds = g_stats.fed_rounds,
                .crc_errors = g_stats.crc_errors,
            };
            fed_send_frame(FED_CMD_STATUS_RESP, from,
                           (uint8_t*)&st, sizeof(st));
            break;
        }

        default:
            snx_printf("[FED] Unknown cmd: 0x%02X\r\n", frame->cmd);
            break;
    }
}

/* ============================================================
 * Public API
 * ============================================================ */

ConsensusState_t g_pending_consensus = {0};

void Fed_Init(void)
{
    memset(&g_rx, 0, sizeof(g_rx));
    memset(g_peer_received, 0, sizeof(g_peer_received));
    memset(&g_stats, 0, sizeof(g_stats));
    memset(&g_pending_consensus, 0, sizeof(g_pending_consensus));
    g_peer_count = 0;
    g_rx_init = 1;
    g_rx.state = RX_WAIT_MAGIC0;
    snx_printf("[FED] Federation init. Node 0x%02X on UART3\r\n", SNX_NODE_ID);
}

/* Poll UART3 RX ring buffer – call from main loop */
void Fed_Poll(void)
{
    uint8_t byte;
    /* Drain ring buffer */
    while (UART3_Read_Byte(&byte)) {
        fed_process_byte(byte);
    }
}

/* Send heartbeat to broadcast */
void Fed_Send_Heartbeat(uint8_t node_state)
{
    fed_send_frame(FED_CMD_HEARTBEAT, 0xFF, &node_state, 1);
}

/* Broadcast our weights to all nodes */
void Fed_Push_Weights(void)
{
    float flat[MLP_TOTAL_PARAMS];
    MLP_Flatten_Weights(flat);
    snx_printf("[FED] Broadcasting weights (%u params, %u bytes)\r\n",
               MLP_TOTAL_PARAMS, (uint32_t)(MLP_TOTAL_PARAMS * sizeof(float)));
    fed_send_frame(FED_CMD_WEIGHT_PUSH, 0xFF,
                   (uint8_t*)flat, MLP_TOTAL_PARAMS * sizeof(float));
    g_stats.frames_sent++;
    UART_Print_FedEvent("WEIGHT_BROADCAST", SNX_NODE_ID, millis());
}

/* Request weights from a specific peer */
void Fed_Request_Weights(uint8_t target_node)
{
    snx_printf("[FED] Requesting weights from node 0x%02X\r\n", target_node);
    fed_send_frame(FED_CMD_WEIGHT_REQ, target_node, NULL, 0);
}

/* Query consensus label from all peers for a feature vector */
void Fed_Query_Label(const float *feat)
{
    memset(&g_pending_consensus, 0, sizeof(g_pending_consensus));
    snx_println("[FED] Querying consensus label from peers...");
    fed_send_frame(FED_CMD_LABEL_QUERY, 0xFF,
                   (const uint8_t*)feat, MLP_INPUT_SIZE * sizeof(float));
    g_pending_consensus.query_ts = millis();
}

/* Wait for consensus responses and compute aggregate label
 * Returns label, sets *confidence to mean confidence, -1 if no quorum */
int Fed_Get_Consensus(const float *local_feat, float *confidence)
{
    uint32_t deadline = g_pending_consensus.query_ts + FED_UART_TIMEOUT_MS;
    /* Poll until quorum or timeout */
    while (millis() < deadline &&
           g_pending_consensus.response_count < SNX_CONSENSUS_QUORUM) {
        Fed_Poll();
    }

    int responses = g_pending_consensus.response_count;
    if (responses < 1) {
        snx_println("[FED] Consensus: no peer responses – using local");
        return MLP_Classify(local_feat, confidence);
    }

    /* Soft-voting: accumulate label probabilities */
    float label_scores[MLP_OUTPUT_SIZE] = {0};
    float total_conf = 0.0f;

    /* Include local vote */
    float local_conf = 0.0f;
    int   local_label = MLP_Classify(local_feat, &local_conf);
    label_scores[local_label] += local_conf;
    total_conf += local_conf;

    /* Include peer votes */
    for (int i = 0; i < FED_MAX_NODES; i++) {
        if (g_pending_consensus.responses[i].valid) {
            int   l = g_pending_consensus.responses[i].label;
            float c = g_pending_consensus.responses[i].conf;
            if (l >= 0 && l < MLP_OUTPUT_SIZE) {
                label_scores[l] += c;
                total_conf += c;
            }
        }
    }

    /* Find winning label */
    int   best_label = 0;
    float best_score = label_scores[0];
    for (int i = 1; i < MLP_OUTPUT_SIZE; i++) {
        if (label_scores[i] > best_score) {
            best_score = label_scores[i];
            best_label = i;
        }
    }

    float voters = (float)(responses + 1);
    if (confidence) *confidence = best_score / voters;

    snx_printf("[FED] Consensus: label=%d conf=%.3f votes=%d+1(local)\r\n",
               best_label, best_score / voters, responses);
    return best_label;
}

/* Aggregate FedAvg from all collected peer weights */
int Fed_Do_FedAvg(void)
{
    int n = 0;
    const float (*peers)[MLP_TOTAL_PARAMS] = NULL;
    float peer_ptrs[FED_MAX_NODES][MLP_TOTAL_PARAMS];

    for (int i = 0; i < FED_MAX_NODES; i++) {
        if (g_peer_received[i]) {
            memcpy(peer_ptrs[n], g_peer_weights[i],
                   MLP_TOTAL_PARAMS * sizeof(float));
            n++;
        }
    }

    if (n == 0) {
        snx_println("[FED] FedAvg: no peer weights collected");
        return 0;
    }

    peers = (const float (*)[MLP_TOTAL_PARAMS])peer_ptrs;
    /* Equal weighting: local = 1/(n+1), each peer = 1/(n+1) */
    float local_w = 1.0f / (float)(n + 1);
    MLP_FedAvg(peers, n, local_w);

    /* Reset peer state */
    memset(g_peer_received, 0, sizeof(g_peer_received));
    g_peer_count = 0;

    snx_printf("[FED] FedAvg complete with %d peers\r\n", n);
    Storage_Log_Event("FedAvg completed");
    return n;
}

/* Check if a peer is alive (heartbeat within last 30s) */
int Fed_Is_Peer_Alive(uint8_t node_id)
{
    if (node_id < 1 || node_id > FED_MAX_NODES) return 0;
    return (millis() - g_last_heartbeat[node_id]) < 30000;
}

/* Get number of alive peers */
int Fed_Count_Live_Peers(void)
{
    int count = 0;
    for (int i = 1; i <= FED_MAX_NODES; i++) {
        if (i != SNX_NODE_ID && Fed_Is_Peer_Alive(i)) count++;
    }
    return count;
}

FedStats_t* Fed_Get_Stats(void) { return &g_stats; }
