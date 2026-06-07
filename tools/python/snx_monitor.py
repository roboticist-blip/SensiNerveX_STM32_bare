#!/usr/bin/env python3
"""
SensiNerveX v2.0 – Python Federation Monitor & Dataset Capture Tool
====================================================================

Runs on Raspberry Pi 4 (or any PC) connected to Node 1 UART2 via USB-UART adapter.

Functions:
  1. DATASET CAPTURE: Reads raw IMU CSV lines from UART2 (PA2/PA3) and saves
     to timestamped CSV files for the open dataset.

  2. SERIAL MONITOR: Pretty-prints all telemetry (inference, training, federation).

  3. FEDERATION PROXY (optional): Bridges UART3 federation bus between nodes
     when nodes are not directly wired to each other (star topology via Pi).

  4. LIVE PLOT: Real-time matplotlib plot of acceleration and class predictions.

Requirements:
    pip install pyserial matplotlib numpy pandas rich

Usage:
    # Basic monitor + dataset capture (connect Node1 UART2 to Pi)
    python3 snx_monitor.py --port /dev/ttyUSB0 --baud 115200

    # Save dataset to custom directory
    python3 snx_monitor.py --port /dev/ttyUSB0 --dataset ./my_dataset

    # Enable live plotting
    python3 snx_monitor.py --port /dev/ttyUSB0 --plot

    # Federation proxy (bridge Node1-UART3 and Node2-UART3 through Pi)
    python3 snx_monitor.py --fed-port /dev/ttyUSB1 --fed-baud 115200

Author: SensiNerveX Research Project
"""

import serial
import argparse
import csv
import os
import sys
import time
import threading
import struct
from datetime import datetime
from pathlib import Path
from collections import deque

try:
    from rich.console import Console
    from rich.table import Table
    from rich.live import Live
    from rich.panel import Panel
    from rich import print as rprint
    RICH_AVAILABLE = True
    console = Console()
except ImportError:
    RICH_AVAILABLE = False
    console = None
    def rprint(s): print(s)

try:
    import matplotlib.pyplot as plt
    import matplotlib.animation as animation
    import numpy as np
    PLOT_AVAILABLE = True
except ImportError:
    PLOT_AVAILABLE = False

# ── Constants ─────────────────────────────────────────────────────────────────
VERSION       = "2.0.0"
CLASS_NAMES   = ["NORMAL", "IMBALANCE", "BEARING_FAULT"]
CLASS_COLORS  = ["green", "yellow", "red"]

# Federation frame magic
FED_MAGIC     = 0x534E5832  # "SNX2"

# ─────────────────────────────────────────────────────────────────────────────
# Dataset writer
# ─────────────────────────────────────────────────────────────────────────────
class DatasetWriter:
    """Writes captured IMU data and features to CSV files."""

    def __init__(self, dataset_dir: str, node_id: int = 1):
        self.dir      = Path(dataset_dir)
        self.node_id  = node_id
        self.ts_str   = datetime.now().strftime("%Y%m%d_%H%M%S")
        self.dir.mkdir(parents=True, exist_ok=True)

        # Raw IMU file
        raw_path = self.dir / f"raw_imu_node{node_id}_{self.ts_str}.csv"
        self.raw_file   = open(raw_path, "w", newline="")
        self.raw_writer = csv.writer(self.raw_file)
        self.raw_writer.writerow(
            ["ts_ms", "ax_raw", "ay_raw", "az_raw",
             "gx_raw", "gy_raw", "gz_raw", "temp_raw",
             "ax_g", "ay_g", "az_g"]
        )

        # Feature file
        feat_path = self.dir / f"features_node{node_id}_{self.ts_str}.csv"
        self.feat_file   = open(feat_path, "w", newline="")
        self.feat_writer = csv.writer(self.feat_file)
        self.feat_writer.writerow(
            ["ts_ms", "rms_x", "rms_y", "rms_z",
             "peak_x", "peak_y", "peak_z",
             "crest_x", "kurtosis_z", "centroid_z", "zcr_z",
             "label", "confidence"]
        )

        # Inference file
        inf_path = self.dir / f"inference_node{node_id}_{self.ts_str}.csv"
        self.inf_file   = open(inf_path, "w", newline="")
        self.inf_writer = csv.writer(self.inf_file)
        self.inf_writer.writerow(
            ["ts_ms", "prob_normal", "prob_imbalance", "prob_bearing",
             "pred_label", "pred_class", "confidence"]
        )

        self.raw_count  = 0
        self.feat_count = 0
        self.inf_count  = 0
        print(f"[Dataset] Writing to: {self.dir}")

    def write_raw(self, ts, ax, ay, az, gx, gy, gz, temp):
        # Convert raw to g (±2g range: scale = 16384 LSB/g)
        ax_g = ax / 16384.0
        ay_g = ay / 16384.0
        az_g = az / 16384.0
        self.raw_writer.writerow([ts, ax, ay, az, gx, gy, gz, temp,
                                   f"{ax_g:.6f}", f"{ay_g:.6f}", f"{az_g:.6f}"])
        self.raw_count += 1
        if self.raw_count % 10000 == 0:
            self.raw_file.flush()

    def write_feature(self, ts, feats, label, conf):
        row = [ts] + [f"{f:.6f}" for f in feats] + [label, f"{conf:.4f}"]
        self.feat_writer.writerow(row)
        self.feat_count += 1
        self.feat_file.flush()

    def write_inference(self, ts, probs, pred_label, conf):
        row = [ts] + [f"{p:.6f}" for p in probs] + [pred_label,
               CLASS_NAMES[pred_label] if pred_label < 3 else "UNKNOWN",
               f"{conf:.4f}"]
        self.inf_writer.writerow(row)
        self.inf_count += 1
        self.inf_file.flush()

    def close(self):
        self.raw_file.flush(); self.raw_file.close()
        self.feat_file.flush(); self.feat_file.close()
        self.inf_file.flush(); self.inf_file.close()
        print(f"\n[Dataset] Saved: {self.raw_count} raw, "
              f"{self.feat_count} features, {self.inf_count} inferences")

    def stats(self):
        return (f"raw={self.raw_count} feat={self.feat_count} "
                f"inf={self.inf_count}")


# ─────────────────────────────────────────────────────────────────────────────
# Line parser
# ─────────────────────────────────────────────────────────────────────────────
class LineParser:
    """Parses SensiNerveX UART telemetry lines."""

    def __init__(self, dataset_writer: DatasetWriter, verbose: bool = True):
        self.ds      = dataset_writer
        self.verbose = verbose
        self.stats   = {
            "raw": 0, "feat": 0, "inf": 0,
            "train": 0, "fed": 0, "other": 0
        }
        # Live state
        self.last_label = -1
        self.last_conf  = 0.0
        self.last_probs = [0.333, 0.333, 0.333]
        self.fsm_state  = "UNKNOWN"

        # Circular buffers for plotting
        self.plot_ax = deque(maxlen=1000)
        self.plot_ay = deque(maxlen=1000)
        self.plot_az = deque(maxlen=1000)
        self.plot_ts = deque(maxlen=1000)
        self.plot_label = deque(maxlen=100)

    def parse_line(self, line: str):
        line = line.strip()
        if not line:
            return

        # ── Raw IMU: "ts_ms,ax,ay,az,gx,gy,gz,temp" ──────────────────
        # (raw lines have no prefix – just comma-separated integers)
        parts = line.split(",")
        if (len(parts) == 8 and
                all(p.lstrip("-").isdigit() for p in parts)):
            try:
                ts, ax, ay, az, gx, gy, gz, temp = [int(p) for p in parts]
                self.ds.write_raw(ts, ax, ay, az, gx, gy, gz, temp)
                # Update plot buffer
                self.plot_ts.append(ts)
                self.plot_ax.append(ax / 16384.0)
                self.plot_ay.append(ay / 16384.0)
                self.plot_az.append(az / 16384.0)
                self.stats["raw"] += 1
                return
            except ValueError:
                pass

        # ── Inference: "[INF]  ts=N | N=... I=... B=... | PRED=... (...%)" ──
        if line.startswith("[INF]"):
            try:
                self._parse_inference(line)
                self.stats["inf"] += 1
            except Exception as e:
                if self.verbose: print(f"[INF parse error] {e}: {line}")
            return

        # ── Feature: "[FEAT] ts,f0,...,f9,label,conf" ──
        if line.startswith("[FEAT]"):
            try:
                self._parse_feature(line)
                self.stats["feat"] += 1
            except Exception as e:
                if self.verbose: print(f"[FEAT parse error] {e}: {line}")
            return

        # ── Training: "[TRAIN] epoch=N loss=... acc=... time=...us" ──
        if line.startswith("[TRAIN]"):
            self._parse_training(line)
            self.stats["train"] += 1
            return

        # ── Federation: "[FED] ..." ──
        if line.startswith("[FED]"):
            if self.verbose:
                print(f"\033[36m{line}\033[0m")   # cyan
            self.stats["fed"] += 1
            return

        # ── FSM state: "[FSM] OLD → NEW ..." ──
        if line.startswith("[FSM]"):
            parts2 = line.split()
            if len(parts2) >= 3:
                self.fsm_state = parts2[2]
            print(f"\033[35m{line}\033[0m")  # magenta
            return

        # ── Banner / boot messages ──
        if line.startswith("╔") or line.startswith("║") or line.startswith("╚"):
            print(f"\033[1m{line}\033[0m")
            return

        # ── Other ──
        self.stats["other"] += 1
        if self.verbose:
            print(line)

    def _parse_inference(self, line: str):
        """Parse: [INF]  ts=N | N=0.3333 I=0.3333 B=0.3333 | PRED=NORMAL (33.3%)"""
        # Extract ts
        ts_part = line.split("ts=")[1].split()[0]
        ts = int(ts_part)

        # Extract probabilities
        n_prob = float(line.split("N=")[1].split()[0])
        i_prob = float(line.split("I=")[1].split()[0])
        b_prob = float(line.split("B=")[1].split()[0])
        probs = [n_prob, i_prob, b_prob]

        # Extract prediction
        pred_str = line.split("PRED=")[1].split()[0]
        pred_label = CLASS_NAMES.index(pred_str) if pred_str in CLASS_NAMES else 0
        conf_str = line.split("(")[1].split("%")[0]
        conf = float(conf_str) / 100.0

        self.last_probs = probs
        self.last_label = pred_label
        self.last_conf  = conf
        self.plot_label.append(pred_label)

        self.ds.write_inference(ts, probs, pred_label, conf)

        # Pretty print
        bar = "█" * int(conf * 20)
        color = "\033[32m" if pred_label == 0 else \
                "\033[33m" if pred_label == 1 else "\033[31m"
        print(f"{color}[INF] ts={ts:8d} | "
              f"N={n_prob:.3f} I={i_prob:.3f} B={b_prob:.3f} | "
              f"PRED={pred_str:15s} {conf*100:5.1f}% |{bar}|\033[0m")

    def _parse_feature(self, line: str):
        """Parse: [FEAT] ts | f0,...,f9 | label conf"""
        # Remove prefix
        data = line[6:].strip()
        parts = data.split()
        if len(parts) < 2:
            return
        ts = int(parts[0])
        # Rest is CSV
        vals = ",".join(parts[1:]).split(",")
        if len(vals) < 12:
            return
        feats = [float(v) for v in vals[:10]]
        label = int(vals[10])
        conf  = float(vals[11])
        self.ds.write_feature(ts, feats, label, conf)

    def _parse_training(self, line: str):
        """Parse: [TRAIN] epoch=N loss=... acc=... time=...us"""
        try:
            ep   = int(line.split("epoch=")[1].split()[0])
            loss = float(line.split("loss=")[1].split()[0])
            acc  = float(line.split("acc=")[1].split()[0])
            dur  = line.split("time=")[1].split("us")[0]
            print(f"\033[33m[TRAIN] epoch={ep} loss={loss:.6f} "
                  f"acc={acc:.4f} time={dur}µs\033[0m")
        except Exception:
            print(line)


# ─────────────────────────────────────────────────────────────────────────────
# Live plotter
# ─────────────────────────────────────────────────────────────────────────────
class LivePlotter:
    def __init__(self, parser: LineParser):
        if not PLOT_AVAILABLE:
            print("[Plot] matplotlib/numpy not available. Install: pip install matplotlib numpy")
            return
        self.parser = parser
        self.fig, self.axes = plt.subplots(3, 1, figsize=(12, 8))
        self.fig.suptitle("SensiNerveX v2.0 – Live Vibration Monitor", fontsize=14)

        # Acceleration subplot
        ax0 = self.axes[0]
        ax0.set_ylabel("Acceleration (g)")
        ax0.set_title("3-axis Acceleration (±2g)")
        self.line_ax, = ax0.plot([], [], "b-", lw=0.5, label="ax")
        self.line_ay, = ax0.plot([], [], "g-", lw=0.5, label="ay")
        self.line_az, = ax0.plot([], [], "r-", lw=0.5, label="az")
        ax0.legend(loc="upper right")
        ax0.set_ylim(-2.5, 2.5)
        ax0.grid(True, alpha=0.3)

        # RMS subplot
        ax1 = self.axes[1]
        ax1.set_ylabel("Class Probability")
        ax1.set_title("MLP Softmax Output")
        self.bars = ax1.bar(CLASS_NAMES, [0.333]*3,
                             color=["green", "orange", "red"], alpha=0.7)
        ax1.set_ylim(0, 1)
        ax1.axhline(0.65, color="orange", linestyle="--", alpha=0.5, label="Zone1")
        ax1.axhline(0.80, color="green",  linestyle="--", alpha=0.5, label="Zone2")
        ax1.legend(loc="upper right")
        ax1.grid(True, axis="y", alpha=0.3)

        # Status text
        ax2 = self.axes[2]
        ax2.axis("off")
        self.status_text = ax2.text(0.05, 0.5, "Initialising...",
                                     transform=ax2.transAxes,
                                     fontsize=11, verticalalignment="center",
                                     fontfamily="monospace")

        plt.tight_layout()

    def update(self, frame):
        if not PLOT_AVAILABLE:
            return
        p = self.parser

        # Update acceleration traces
        if len(p.plot_ts) > 1:
            xs = list(range(len(p.plot_ax)))
            self.line_ax.set_data(xs, list(p.plot_ax))
            self.line_ay.set_data(xs, list(p.plot_ay))
            self.line_az.set_data(xs, list(p.plot_az))
            self.axes[0].set_xlim(0, len(xs))

        # Update class bars
        for bar, prob in zip(self.bars, p.last_probs):
            bar.set_height(prob)

        # Update status
        label_name = CLASS_NAMES[p.last_label] if 0 <= p.last_label < 3 else "?"
        status = (
            f"State: {p.fsm_state:15s}  |  "
            f"Pred: {label_name:15s}  |  Conf: {p.last_conf*100:.1f}%\n"
            f"Samples: raw={p.stats['raw']:,}  inf={p.stats['inf']:,}  "
            f"fed={p.stats['fed']:,}"
        )
        self.status_text.set_text(status)

        return (self.line_ax, self.line_ay, self.line_az,
                *self.bars, self.status_text)

    def run(self):
        if not PLOT_AVAILABLE:
            return
        ani = animation.FuncAnimation(
            self.fig, self.update,
            interval=200, blit=False, cache_frame_data=False
        )
        plt.show()


# ─────────────────────────────────────────────────────────────────────────────
# UART reader thread
# ─────────────────────────────────────────────────────────────────────────────
class UARTReader:
    def __init__(self, port: str, baud: int, parser: LineParser):
        self.port   = port
        self.baud   = baud
        self.parser = parser
        self.ser    = None
        self._stop  = threading.Event()

    def connect(self):
        print(f"[UART] Connecting to {self.port} @ {self.baud} baud...")
        self.ser = serial.Serial(
            port=self.port, baudrate=self.baud,
            bytesize=serial.EIGHTBITS,
            parity=serial.PARITY_NONE,
            stopbits=serial.STOPBITS_ONE,
            timeout=1.0
        )
        print(f"[UART] Connected. Waiting for SensiNerveX...")

    def run(self):
        buf = ""
        while not self._stop.is_set():
            try:
                if self.ser.in_waiting > 0:
                    chunk = self.ser.read(self.ser.in_waiting).decode("ascii",
                                                                       errors="replace")
                    buf += chunk
                    while "\n" in buf:
                        line, buf = buf.split("\n", 1)
                        self.parser.parse_line(line)
                else:
                    time.sleep(0.001)
            except serial.SerialException as e:
                print(f"[UART] Serial error: {e}")
                time.sleep(1)
            except Exception as e:
                print(f"[UART] Error: {e}")

    def stop(self):
        self._stop.set()
        if self.ser:
            self.ser.close()


# ─────────────────────────────────────────────────────────────────────────────
# Periodic stats printer
# ─────────────────────────────────────────────────────────────────────────────
def stats_thread(parser: LineParser, ds: DatasetWriter, interval: int = 30):
    while True:
        time.sleep(interval)
        s = parser.stats
        print(f"\n\033[1m[STATS] {datetime.now().strftime('%H:%M:%S')} | "
              f"raw={s['raw']:,} feat={s['feat']:,} inf={s['inf']:,} "
              f"train={s['train']:,} fed={s['fed']:,} | "
              f"Dataset: {ds.stats()}\033[0m\n")


# ─────────────────────────────────────────────────────────────────────────────
# Main
# ─────────────────────────────────────────────────────────────────────────────
def main():
    parser = argparse.ArgumentParser(
        description="SensiNerveX v2.0 Monitor + Dataset Capture"
    )
    parser.add_argument("--port",    default="/dev/ttyUSB0",
                        help="Serial port (UART2 of Node 1)")
    parser.add_argument("--baud",    type=int, default=115200,
                        help="Baud rate (default: 115200)")
    parser.add_argument("--dataset", default="./snx_dataset",
                        help="Dataset output directory")
    parser.add_argument("--node",    type=int, default=1,
                        help="Node ID being monitored (for file naming)")
    parser.add_argument("--plot",    action="store_true",
                        help="Enable live matplotlib plot")
    parser.add_argument("--quiet",   action="store_true",
                        help="Suppress non-critical output")
    args = parser.parse_args()

    print(f"\n{'='*60}")
    print(f"  SensiNerveX v{VERSION} – Monitor & Dataset Capture Tool")
    print(f"  Node {args.node} | Port: {args.port} | Baud: {args.baud}")
    print(f"  Dataset: {args.dataset}")
    print(f"{'='*60}\n")

    # Setup
    ds     = DatasetWriter(args.dataset, args.node)
    lp     = LineParser(ds, verbose=not args.quiet)
    reader = UARTReader(args.port, args.baud, lp)

    try:
        reader.connect()
    except serial.SerialException as e:
        print(f"[ERROR] Cannot open {args.port}: {e}")
        print("        Check port name and ensure USB-UART adapter is connected.")
        print("        Linux: ls /dev/ttyUSB*")
        print("        Mac:   ls /dev/tty.usbserial*")
        print("        Win:   COMx (check Device Manager)")
        sys.exit(1)

    # Start UART reader thread
    t_uart = threading.Thread(target=reader.run, daemon=True)
    t_uart.start()

    # Start stats thread
    t_stats = threading.Thread(target=stats_thread, args=(lp, ds, 30), daemon=True)
    t_stats.start()

    print(f"[INFO] Streaming started. Press Ctrl+C to stop and save dataset.\n")

    try:
        if args.plot and PLOT_AVAILABLE:
            plotter = LivePlotter(lp)
            # Plot runs in main thread (matplotlib requirement)
            plotter.run()
        else:
            if args.plot and not PLOT_AVAILABLE:
                print("[Plot] Install matplotlib: pip install matplotlib numpy")
            # Main thread: just wait
            while True:
                time.sleep(1)
    except KeyboardInterrupt:
        print("\n\n[INFO] Stopping capture...")
        reader.stop()
        ds.close()
        s = lp.stats
        print(f"[INFO] Final stats: raw={s['raw']:,} feat={s['feat']:,} "
              f"inf={s['inf']:,} fed={s['fed']:,}")
        print(f"[INFO] Dataset saved to: {args.dataset}")
        print("[INFO] Goodbye.")


if __name__ == "__main__":
    main()
