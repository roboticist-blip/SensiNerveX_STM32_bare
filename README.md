# SensiNerveX v2.0
## Autonomous Federated Vibration Intelligence System

[![Platform](https://img.shields.io/badge/platform-STM32F405RGT6-blue)]()
[![Architecture](https://img.shields.io/badge/architecture-Cortex--M4%20168MHz-green)]()
[![ML](https://img.shields.io/badge/ML-MLP%2010→16→3%20%7C%20227%20params-orange)]()
[![License](https://img.shields.io/badge/license-MIT-lightgrey)]()

A **bare-metal** (no HAL, no RTOS, no ML framework) industrial condition monitoring
system implementing **federated learning with autonomous label generation** on
STM32F405RGT6 microcontrollers.

---

### Research Contribution

> **Autonomous label generation via federated label consensus** across multiple
> edge nodes — eliminating manual labelling and mode switching during deployment.
> Combined with on-device backpropagation in pure C.

**Key novelties:**
1. **Zero-label-cost deployment** — nodes collaboratively generate labels via
   softmax consensus, no human annotation required post-commissioning
2. **Truly bare-metal FL** — full backpropagation, Xavier init, SGD+momentum,
   L2 regularisation, all in 64 KB CCM SRAM, no ML framework
3. **Open dataset pipeline** — raw 1 kHz IMU data streamed to UART for reproducible
   research; complete dataset collection tooling included
4. **7-state autonomous FSM** — self-organising operating modes (COLLECT →
   CONSENSUS → LABEL → TRAIN → FEDAVG) with graceful FALLBACK

---

### System Architecture

```
┌─────────────────────────────────────────────────────────┐
│                  SensiNerveX Node (×3)                  │
│                 STM32F405RGT6 @ 168 MHz                 │
├──────────────┬──────────────────┬───────────────────────┤
│  MPU-6050    │   Feature        │   MLP 10→16→3         │
│  1 kHz       │   Extraction     │   227 params           │
│  I2C1 Fast   │   10 features    │   CCM SRAM            │
│  PB6/PB7     │   512-sample win │   Xavier init         │
│              │   Goertzel, RMS  │   ReLU/Softmax        │
│              │   Kurtosis, ZCR  │   Backpropagation     │
├──────────────┴──────────────────┴───────────────────────┤
│              Autonomous 7-State FSM Supervisor           │
│  IDLE→COLLECT→CONSENSUS→LABEL_BUFFER→TRAIN→FEDAVG       │
│                        ↕ FALLBACK                       │
├──────────────┬──────────────────┬───────────────────────┤
│  SD Card     │   UART2          │   UART3 Federation    │
│  SPI1 Fast   │   115200 baud    │   115200 baud         │
│  FatFS       │   Raw IMU CSV    │   Binary frame        │
│  PA4-PA7     │   Open dataset   │   CRC-16/CCITT        │
│  weights.bin │   Telemetry      │   PB10/PB11           │
└──────────────┴──────────────────┴───────────────────────┘
```

---

### Fault Classification

| Class | Label | Condition          |
|-------|-------|--------------------|
| 0     | 0     | Normal operation   |
| 1     | 1     | Mass imbalance     |
| 2     | 2     | Bearing fault      |

---

### Quick Start

```bash
# 1. Get toolchain
sudo apt install gcc-arm-none-eabi cmake openocd

# 2. Get FatFS (see docs/SETUP_GUIDE.md §4)
cd fs/fatfs && wget http://elm-chan.org/fsw/ff/arc/ff15b.zip && unzip ff15b.zip

# 3. Build Node 1
mkdir build_node1 && cd build_node1
cmake .. -DCMAKE_TOOLCHAIN_FILE=../scripts/arm-none-eabi.cmake \
         -DCMAKE_BUILD_TYPE=Release -DSNX_NODE_ID=0x01
make -j4

# 4. Flash
make flash   # requires OpenOCD + ST-Link

# 5. Monitor + capture dataset
pip3 install pyserial matplotlib rich
python3 tools/python/snx_monitor.py --port /dev/ttyUSB0 --plot
```

---

### File Structure

```
SensiNerveX_v2/
├── inc/                    ← All headers
│   ├── snx_config.h        ← Master config (node ID, thresholds, pin map)
│   ├── stm32f405_regs.h    ← Peripheral register map
│   └── *.h
├── src/                    ← Core application
│   ├── main.c              ← Entry point, orchestration
│   ├── system_init.c       ← Clock, GPIO, SysTick, DWT, IWDG
│   ├── features.c          ← 10-feature extraction (RMS, Peak, Kurtosis, Goertzel)
│   └── supervisor.c        ← 7-state autonomous FSM
├── drivers/                ← Bare-metal peripheral drivers
│   ├── uart/uart_driver.c  ← USART2 (debug) + USART3 (federation), ring buffer
│   ├── i2c/i2c_driver.c    ← I2C1, polling, bus recovery
│   ├── spi/spi_driver.c    ← SPI1 for SD card
│   └── mpu6050/            ← MPU-6050, burst read, calibration
├── ml/
│   └── mlp.c               ← MLP, Xavier init, forward, backprop, FedAvg
├── fs/
│   ├── sd_storage.c        ← FatFS interface, weight file, CSV logs
│   └── fatfs/              ← FatFS library (download separately)
├── fed/
│   └── federation.c        ← UART framing, consensus, weight exchange
├── startup/
│   └── startup_stm32f405.s ← Vector table, Reset_Handler, section copy
├── ld/
│   └── STM32F405RGTx_FLASH.ld ← Linker script with .ccmram section
├── scripts/
│   └── arm-none-eabi.cmake ← Cross-compilation toolchain
├── tools/python/
│   ├── snx_monitor.py      ← Serial monitor + dataset capture + live plot
│   └── snx_fedavg_server.py← Python FedAvg aggregation server for RPi/PC
└── docs/
    └── SETUP_GUIDE.md      ← Complete hardware setup and build instructions
```

---

### Key Parameters (`inc/snx_config.h`)

| Parameter              | Default   | Description                            |
|-----------------------|-----------|----------------------------------------|
| `SNX_NODE_ID`          | 0x01      | Node identity (set per-node at compile)|
| `SNX_WINDOW_SAMPLES`   | 512       | Samples per feature window (512 ms)    |
| `SNX_FEATURE_DIM`      | 10        | MLP input features                     |
| `MLP_HIDDEN_SIZE`      | 16        | Hidden neurons                         |
| `MLP_OUTPUT_SIZE`      | 3         | Output classes                         |
| `MLP_LEARNING_RATE`    | 0.01      | SGD learning rate                      |
| `MLP_MOMENTUM`         | 0.9       | SGD momentum                           |
| `SNX_CONF_ZONE1_THRESH`| 0.65      | Below → request consensus              |
| `SNX_CONF_ZONE2_THRESH`| 0.80      | Above → accept autonomous label        |
| `SNX_LOW_CONF_STREAK`  | 15        | Consecutive low-conf → FALLBACK        |
| `SNX_LABEL_BUFFER_MIN` | 30        | Min samples before training            |

---

### Publication

**Target journals:** IEEE Sensors Journal, IEEE Internet of Things Journal

**Citation (bibtex placeholder):**
```bibtex
@article{sensinervex2025,
  title   = {SensiNerveX: Autonomous Federated Vibration Intelligence
             with On-Device Label Generation for Industrial IoT},
  author  = {[Author]},
  journal = {IEEE Sensors Journal},
  year    = {2025},
}
```

---

*Built with ❤️ and zero HAL. Every register touched by hand.*
