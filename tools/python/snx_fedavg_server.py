#!/usr/bin/env python3
"""
SensiNerveX v2.0 – Python FedAvg Aggregation Server
====================================================

Runs on Raspberry Pi 4 connected to all 3 nodes via USB-UART adapters
(or RS-485 bus bridge). Acts as a trusted aggregator for federated learning.

Architecture:
    [Node1 UART3] ─── USB-UART ─── [RPi4 ttyUSB0]
    [Node2 UART3] ─── USB-UART ─── [RPi4 ttyUSB1]
    [Node3 UART3] ─── USB-UART ─── [RPi4 ttyUSB2]

Protocol:
    Same binary framing as on-device federation (see federation.c)
    MAGIC(4) + CMD(1) + FROM(1) + TO(1) + LEN(2) + PAYLOAD(N) + CRC(2)

This server:
  1. Listens for FED_CMD_WEIGHT_PUSH from all nodes
  2. When >= 2 nodes have submitted, runs FedAvg
  3. Broadcasts averaged weights back to all nodes
  4. Logs training round metrics to CSV

Also provides a REST API for monitoring (Flask, optional).

Requirements:
    pip install pyserial numpy flask

Usage:
    # 3-node aggregation
    python3 snx_fedavg_server.py \
        --ports /dev/ttyUSB0 /dev/ttyUSB1 /dev/ttyUSB2 \
        --baud 115200 --min-nodes 2

    # Single node (for testing)
    python3 snx_fedavg_server.py --ports /dev/ttyUSB0
"""

import serial
import struct
import numpy as np
import argparse
import threading
import time
import csv
import os
from datetime import datetime
from pathlib import Path

# ── Constants matching snx_config.h ──────────────────────────────────────────
FED_MAGIC          = 0x534E5832          # "SNX2"
MLP_TOTAL_PARAMS   = 227
WEIGHT_BYTES       = MLP_TOTAL_PARAMS * 4  # 908 bytes

FED_CMD_WEIGHT_PUSH = 0x01
FED_CMD_WEIGHT_REQ  = 0x02
FED_CMD_WEIGHT_ACK  = 0x03
FED_CMD_HEARTBEAT   = 0x04
FED_CMD_STATUS_RESP = 0x08

BROADCAST_ADDR = 0xFF
SERVER_NODE_ID = 0x00   # Pi aggregator uses node 0

# ─────────────────────────────────────────────────────────────────────────────
# CRC-16/CCITT
# ─────────────────────────────────────────────────────────────────────────────
def crc16_ccitt(data: bytes) -> int:
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if (crc & 0x8000) else (crc << 1) & 0xFFFF
    return crc


# ─────────────────────────────────────────────────────────────────────────────
# Frame builder
# ─────────────────────────────────────────────────────────────────────────────
def build_frame(cmd: int, to: int, payload: bytes) -> bytes:
    magic = struct.pack(">I", FED_MAGIC)
    header = bytes([cmd, SERVER_NODE_ID, to]) + struct.pack(">H", len(payload))
    crc_data = header + payload
    crc = crc16_ccitt(crc_data)
    return magic + header + payload + struct.pack(">H", crc)


# ─────────────────────────────────────────────────────────────────────────────
# Frame parser (state machine)
# ─────────────────────────────────────────────────────────────────────────────
class FrameParser:
    MAGIC_BYTES = struct.pack(">I", FED_MAGIC)

    def __init__(self):
        self._buf    = bytearray()
        self._frames = []

    def feed(self, data: bytes):
        self._buf.extend(data)
        self._try_parse()

    def get_frames(self):
        frames, self._frames = self._frames, []
        return frames

    def _try_parse(self):
        while True:
            # Find magic
            idx = self._buf.find(self.MAGIC_BYTES)
            if idx < 0:
                self._buf = self._buf[-3:]  # keep partial magic
                return
            if idx > 0:
                self._buf = self._buf[idx:]

            # Need at least: magic(4) + cmd(1) + from(1) + to(1) + len(2) + crc(2) = 11
            if len(self._buf) < 11:
                return

            # Parse header
            cmd     = self._buf[4]
            from_id = self._buf[5]
            to_id   = self._buf[6]
            plen    = struct.unpack(">H", self._buf[7:9])[0]
            total   = 9 + plen + 2

            if len(self._buf) < total:
                return  # not enough data yet

            payload  = bytes(self._buf[9:9 + plen])
            crc_recv = struct.unpack(">H", self._buf[9 + plen:9 + plen + 2])[0]

            # Verify CRC
            crc_data = bytes([cmd, from_id, to_id]) + struct.pack(">H", plen) + payload
            crc_calc = crc16_ccitt(crc_data)

            if crc_calc == crc_recv:
                self._frames.append({
                    "cmd":     cmd,
                    "from_id": from_id,
                    "to_id":   to_id,
                    "payload": payload,
                })
            else:
                print(f"[CRC] error from node {from_id:#04x}: "
                      f"got {crc_recv:#06x}, expected {crc_calc:#06x}")

            self._buf = self._buf[total:]


# ─────────────────────────────────────────────────────────────────────────────
# Per-node serial connection
# ─────────────────────────────────────────────────────────────────────────────
class NodeConnection:
    def __init__(self, port: str, baud: int, node_hint: int):
        self.port       = port
        self.baud       = baud
        self.node_hint  = node_hint  # expected node ID (may differ)
        self.actual_id  = None
        self.ser        = None
        self.parser     = FrameParser()
        self._lock      = threading.Lock()
        self._connected = False
        self.last_rx    = 0.0

    def connect(self):
        print(f"[NODE{self.node_hint}] Connecting to {self.port} @ {self.baud}...")
        self.ser = serial.Serial(self.port, self.baud, timeout=0.1)
        self._connected = True
        print(f"[NODE{self.node_hint}] Connected.")

    def read_frames(self):
        if not self._connected:
            return []
        try:
            data = self.ser.read(self.ser.in_waiting or 1)
            if data:
                self.parser.feed(data)
                self.last_rx = time.time()
        except serial.SerialException as e:
            print(f"[NODE{self.node_hint}] Read error: {e}")
        return self.parser.get_frames()

    def send_frame(self, cmd: int, to: int, payload: bytes):
        if not self._connected:
            return
        frame = build_frame(cmd, to, payload)
        with self._lock:
            try:
                self.ser.write(frame)
                self.ser.flush()
            except serial.SerialException as e:
                print(f"[NODE{self.node_hint}] Write error: {e}")

    def is_alive(self, timeout: float = 30.0) -> bool:
        return time.time() - self.last_rx < timeout


# ─────────────────────────────────────────────────────────────────────────────
# FedAvg Aggregator
# ─────────────────────────────────────────────────────────────────────────────
class FedAvgAggregator:
    def __init__(self, nodes: list, min_nodes: int, log_dir: str):
        self.nodes     = nodes      # list of NodeConnection
        self.min_nodes = min_nodes
        self.log_dir   = Path(log_dir)
        self.log_dir.mkdir(parents=True, exist_ok=True)

        # Weight collection {node_id: np.array(227)}
        self.collected   = {}
        self.round_num   = 0
        self._lock       = threading.Lock()

        # Logging
        ts = datetime.now().strftime("%Y%m%d_%H%M%S")
        log_path = self.log_dir / f"fedavg_log_{ts}.csv"
        self.log_file   = open(log_path, "w", newline="")
        self.log_writer = csv.writer(self.log_file)
        self.log_writer.writerow([
            "timestamp", "round", "nodes_participated",
            "weight_mean", "weight_std", "weight_min", "weight_max"
        ])
        print(f"[FedAvg] Logging to {log_path}")

    def submit_weights(self, node_id: int, weights: np.ndarray):
        with self._lock:
            print(f"[FedAvg] Received weights from node {node_id:#04x} "
                  f"(mean={weights.mean():.4f}, std={weights.std():.4f})")
            self.collected[node_id] = weights

            if len(self.collected) >= self.min_nodes:
                self._run_fedavg()

    def _run_fedavg(self):
        self.round_num += 1
        n = len(self.collected)
        print(f"\n[FedAvg] === Round {self.round_num}: aggregating {n} nodes ===")

        # Equal-weight average
        stacked = np.stack(list(self.collected.values()), axis=0)
        averaged = stacked.mean(axis=0)

        # Log
        self.log_writer.writerow([
            datetime.now().isoformat(),
            self.round_num, n,
            f"{averaged.mean():.6f}",
            f"{averaged.std():.6f}",
            f"{averaged.min():.6f}",
            f"{averaged.max():.6f}",
        ])
        self.log_file.flush()

        # Convert averaged weights to bytes
        payload = averaged.astype(np.float32).tobytes()
        assert len(payload) == WEIGHT_BYTES, f"Expected {WEIGHT_BYTES} bytes, got {len(payload)}"

        # Broadcast back to all nodes
        print(f"[FedAvg] Broadcasting averaged weights ({WEIGHT_BYTES} bytes)...")
        for node in self.nodes:
            node.send_frame(FED_CMD_WEIGHT_PUSH, BROADCAST_ADDR, payload)
            print(f"[FedAvg]   → Sent to {node.port}")
            time.sleep(0.05)  # brief gap between sends

        # Clear collected for next round
        self.collected.clear()
        print(f"[FedAvg] Round {self.round_num} complete.\n")

    def close(self):
        self.log_file.flush()
        self.log_file.close()


# ─────────────────────────────────────────────────────────────────────────────
# Main server loop
# ─────────────────────────────────────────────────────────────────────────────
def server_loop(nodes: list, aggregator: FedAvgAggregator, stop_event: threading.Event):
    print("[Server] Listening for weight submissions from nodes...")
    while not stop_event.is_set():
        for node in nodes:
            frames = node.read_frames()
            for frame in frames:
                cmd  = frame["cmd"]
                from_id = frame["from_id"]

                if cmd == FED_CMD_WEIGHT_PUSH:
                    payload = frame["payload"]
                    if len(payload) == WEIGHT_BYTES:
                        weights = np.frombuffer(payload, dtype=np.float32).copy()
                        aggregator.submit_weights(from_id, weights)
                        # Send ACK
                        node.send_frame(FED_CMD_WEIGHT_ACK, from_id, bytes([0x00]))
                    else:
                        print(f"[Server] Bad weight payload from {from_id:#04x}: "
                              f"{len(payload)} bytes (expected {WEIGHT_BYTES})")

                elif cmd == FED_CMD_HEARTBEAT:
                    node.actual_id = from_id
                    if frame.get("from_id") != node.node_hint:
                        print(f"[Server] Node {from_id:#04x} on {node.port} "
                              f"(expected {node.node_hint:#04x})")
                elif cmd == FED_CMD_STATUS_RESP:
                    # Unpack StatusPacket_t
                    if len(payload) >= 9:
                        nid, uptime, rounds, errors = struct.unpack("<BIII", payload[:13])
                        print(f"[Status] Node {nid:#04x}: uptime={uptime}ms "
                              f"rounds={rounds} crc_err={errors}")

        time.sleep(0.01)  # 10ms poll rate


# ─────────────────────────────────────────────────────────────────────────────
# Heartbeat sender: prove server is alive to nodes
# ─────────────────────────────────────────────────────────────────────────────
def heartbeat_loop(nodes: list, stop_event: threading.Event, interval: float = 5.0):
    while not stop_event.is_set():
        for node in nodes:
            node.send_frame(FED_CMD_HEARTBEAT, BROADCAST_ADDR, bytes([0xFF]))
        time.sleep(interval)


# ─────────────────────────────────────────────────────────────────────────────
# Main
# ─────────────────────────────────────────────────────────────────────────────
def main():
    parser = argparse.ArgumentParser(
        description="SensiNerveX FedAvg Aggregation Server"
    )
    parser.add_argument("--ports",    nargs="+",
                        default=["/dev/ttyUSB0"],
                        help="Serial ports for each node (space-separated)")
    parser.add_argument("--baud",    type=int, default=115200)
    parser.add_argument("--min-nodes", type=int, default=2,
                        help="Minimum nodes before FedAvg triggers")
    parser.add_argument("--log-dir", default="./fed_logs",
                        help="Directory for FedAvg logs")
    args = parser.parse_args()

    print(f"\n{'='*60}")
    print(f"  SensiNerveX v2.0 – FedAvg Aggregation Server")
    print(f"  Ports: {args.ports}")
    print(f"  Baud:  {args.baud}")
    print(f"  Min nodes for aggregation: {args.min_nodes}")
    print(f"{'='*60}\n")

    # Create node connections
    nodes = []
    for i, port in enumerate(args.ports):
        nc = NodeConnection(port, args.baud, node_hint=i + 1)
        try:
            nc.connect()
            nodes.append(nc)
        except serial.SerialException as e:
            print(f"[ERROR] Cannot connect to {port}: {e}")

    if not nodes:
        print("[ERROR] No nodes connected. Exiting.")
        return

    aggregator  = FedAvgAggregator(nodes, args.min_nodes, args.log_dir)
    stop_event  = threading.Event()

    t_server = threading.Thread(target=server_loop,
                                args=(nodes, aggregator, stop_event),
                                daemon=True)
    t_hb = threading.Thread(target=heartbeat_loop,
                             args=(nodes, stop_event, 5.0),
                             daemon=True)
    t_server.start()
    t_hb.start()

    print(f"[Server] Running. Ctrl+C to stop.\n")
    try:
        while True:
            time.sleep(10)
            # Periodic live status
            print(f"[Server] tick | round={aggregator.round_num} "
                  f"waiting={len(aggregator.collected)}/{args.min_nodes}")
    except KeyboardInterrupt:
        print("\n[Server] Stopping...")
        stop_event.set()
        aggregator.close()
        for node in nodes:
            if node.ser:
                node.ser.close()
        print(f"[Server] Done. {aggregator.round_num} FedAvg rounds completed.")


if __name__ == "__main__":
    main()
