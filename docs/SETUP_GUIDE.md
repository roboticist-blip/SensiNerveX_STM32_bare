# SensiNerveX v2.0 – Complete Setup & Deployment Guide
## Bare-Metal Federated Vibration Intelligence on STM32F405RGT6

---

## Table of Contents
1. [Hardware Requirements](#1-hardware-requirements)
2. [Wiring Diagrams](#2-wiring-diagrams)
3. [Toolchain Installation](#3-toolchain-installation)
4. [FatFS Library Setup](#4-fatfs-library-setup)
5. [Building the Firmware](#5-building-the-firmware)
6. [Flashing All Three Nodes](#6-flashing-all-three-nodes)
7. [Serial Monitor & Dataset Capture](#7-serial-monitor--dataset-capture)
8. [First Boot Procedure](#8-first-boot-procedure)
9. [Pre-Training (Commissioning)](#9-pre-training-commissioning)
10. [Federation Bus Wiring](#10-federation-bus-wiring)
11. [Python Tools Setup](#11-python-tools-setup)
12. [SD Card Preparation](#12-sd-card-preparation)
13. [Debugging Tips](#13-debugging-tips)
14. [Open Dataset Collection Protocol](#14-open-dataset-collection-protocol)
15. [Memory Map & Resource Usage](#15-memory-map--resource-usage)
16. [Scaling & Future Hardware](#16-scaling--future-hardware)

---

## 1. Hardware Requirements

### Per Node (×3)
| Component        | Part                                  | Notes                                  |
|-----------------|---------------------------------------|----------------------------------------|
| MCU Board       | WeAct STM32F405RGT6 CoreBoard         | 64-pin, 8 MHz crystal                 |
| IMU             | MPU-6050 module (GY-521)             | I2C, 3.3V, 4.7kΩ pull-ups on SDA/SCL|
| Storage         | MicroSD card module (SPI)            | Class 10, 4–32 GB, FAT32             |
| Debug/Dataset   | USB-UART adapter (CH340/CP2102)      | Connect to PA2(TX)/PA3(RX)           |

### For Federation
| Component        | Part                                  | Notes                                  |
|-----------------|---------------------------------------|----------------------------------------|
| Federation host | Raspberry Pi 4 (or any PC)           | Optional – nodes can chain directly   |
| USB-UART (×3)   | CH340G / CP2102 / FTDI               | One per node UART3                    |
| OR: RS-485      | MAX485 module (×3) + twisted pair    | Better for >1m cable runs             |

### Tools
- ST-Link V2 (or WeAct board has built-in SWD via USB-C)
- Soldering iron (if modifying breakout boards)
- Logic analyser (optional but very helpful for debugging)
- Oscilloscope (optional, for clock verification)

---

## 2. Wiring Diagrams

### MPU-6050 → STM32F405 (I2C1)

```
MPU-6050 GY-521          STM32F405RGT6
─────────────────         ─────────────
VCC  ─────────────────── 3.3V
GND  ─────────────────── GND
SCL  ──[4.7kΩ]──3.3V    PB6  (I2C1_SCL, AF4)
     ──────────────────── PB6
SDA  ──[4.7kΩ]──3.3V    PB7  (I2C1_SDA, AF4)
     ──────────────────── PB7
INT  ─────────────────── PB0  (optional, MPU interrupt)
AD0  ─────────────────── GND  (I2C address = 0x68)
```

**IMPORTANT:** External 4.7 kΩ pull-up resistors on SDA/SCL to 3.3V are
**mandatory**. The internal pull-ups on PB6/PB7 are weak (~50 kΩ) and
insufficient for reliable 400 kHz operation.

### SD Card Module → STM32F405 (SPI1)

```
SD Module (SPI)           STM32F405RGT6
──────────────────         ─────────────
VCC  ─────────────────── 3.3V
GND  ─────────────────── GND
CS   ─────────────────── PA4  (GPIO output)
MOSI ─────────────────── PA7  (SPI1_MOSI, AF5)
MISO ─────────────────── PA6  (SPI1_MISO, AF5)
SCK  ─────────────────── PA5  (SPI1_CLK,  AF5)
```

### Debug/Dataset UART → PC/Pi

```
STM32F405RGT6             USB-UART Adapter
─────────────             ─────────────────
PA2 (USART2_TX) ───────── RX
PA3 (USART2_RX) ───────── TX
GND             ───────── GND
```
Baud: **115200**, 8N1. Use minicom, PuTTY, or `snx_monitor.py`.

### Federation UART → Other Nodes (UART3)

**Direct node-to-node (≤30 cm cables):**
```
Node 1 PB10 (TX3) ──────── Node 2 PB11 (RX3)
Node 1 PB11 (RX3) ──────── Node 2 PB10 (TX3)
Node 1 GND        ──────── Node 2 GND
```

**For 3 nodes via RS-485 (recommended for >30 cm):**
```
Each node: PB10→MAX485 DI, PB11→MAX485 RO, DE/RE tied to 3.3V
All MAX485 A/B terminals connected in parallel on twisted pair
```

---

## 3. Toolchain Installation

### Linux (Ubuntu/Debian)

```bash
# Install ARM GCC toolchain
sudo apt update
sudo apt install -y gcc-arm-none-eabi binutils-arm-none-eabi \
                    cmake make git openocd

# Verify
arm-none-eabi-gcc --version
# Expected: arm-none-eabi-gcc (GNU Arm Embedded...) 10.x.x or newer

# Install Python tools
pip3 install pyserial matplotlib numpy pandas rich
```

### macOS

```bash
# Install Homebrew if not present
/bin/bash -c "$(curl -fsSL https://raw.githubusercontent.com/Homebrew/install/HEAD/install.sh)"

# ARM toolchain
brew install --cask gcc-arm-embedded
brew install cmake openocd

# Python tools
pip3 install pyserial matplotlib numpy pandas rich
```

### Windows

1. Download **GNU Arm Embedded Toolchain** from:
   https://developer.arm.com/downloads/-/gnu-rm
   Install to `C:\Program Files (x86)\GNU Arm Embedded Toolchain\`

2. Download **CMake** from https://cmake.org/download/

3. Download **OpenOCD** from https://openocd.org/pages/getting-openocd.html
   Extract to `C:\openocd\`

4. Add all three to `PATH` environment variable.

5. Python:
   ```cmd
   pip install pyserial matplotlib numpy pandas rich
   ```

### Verify Toolchain

```bash
arm-none-eabi-gcc --version
arm-none-eabi-size --version
cmake --version
openocd --version
```

---

## 4. FatFS Library Setup

FatFS (chan's Generic FAT Filesystem Module) is **not included** in this repo
because of licensing. Download it separately:

```bash
# Download FatFS R0.15b
cd SensiNerveX_v2/fs/fatfs/
wget http://elm-chan.org/fsw/ff/arc/ff15b.zip
unzip ff15b.zip
# Copy the required files:
cp source/ff.c   ./
cp source/ff.h   ./
cp source/diskio.h ./
# ffconf.h is already provided in this repo – do NOT overwrite it
# ffsystem.c and ffunicode.c are already provided
```

OR use the FatFS files from STM32CubeF4 package:
```bash
# From STM32CubeF4 repository
cp STM32CubeF4/Middlewares/Third_Party/FatFs/src/ff.c fs/fatfs/
cp STM32CubeF4/Middlewares/Third_Party/FatFs/src/ff.h fs/fatfs/
cp STM32CubeF4/Middlewares/Third_Party/FatFs/src/diskio.h fs/fatfs/
cp STM32CubeF4/Middlewares/Third_Party/FatFs/src/ffunicode.c fs/fatfs/
```

**Required files in `fs/fatfs/`:**
```
ff.c            ← main FatFS implementation
ff.h            ← FatFS header
diskio.h        ← disk I/O interface header
ffconf.h        ← already provided (tuned for SensiNerveX)
ffsystem.c      ← already provided (bare-metal stubs)
ffunicode.c     ← already provided (minimal Unicode)
```

---

## 5. Building the Firmware

### Project Structure Verification

```bash
cd SensiNerveX_v2/
find . -name "*.c" -o -name "*.h" -o -name "*.s" | sort
```

Expected key files:
```
./inc/snx_config.h         ← Master config (review before building!)
./inc/stm32f405_regs.h     ← Register map
./startup/startup_stm32f405.s
./ld/STM32F405RGTx_FLASH.ld
./src/main.c
./src/system_init.c
./src/features.c
./src/supervisor.c
./drivers/uart/uart_driver.c
./drivers/i2c/i2c_driver.c
./drivers/spi/spi_driver.c
./drivers/mpu6050/mpu6050_driver.c
./ml/mlp.c
./fs/sd_storage.c
./fs/fatfs/ff.c            ← Download separately!
./fed/federation.c
```

### Build Node 1

```bash
mkdir -p build_node1 && cd build_node1

cmake .. \
  -DCMAKE_TOOLCHAIN_FILE=../scripts/arm-none-eabi.cmake \
  -DCMAKE_BUILD_TYPE=Release \
  -DSNX_NODE_ID=0x01

make -j4

# Output:
ls -lh SensiNerveX.elf SensiNerveX.bin SensiNerveX.hex
# Expected size: ~20-30 KB flash, ~8-12 KB RAM
```

### Build Node 2 and Node 3

```bash
# Node 2
mkdir -p ../build_node2 && cd ../build_node2
cmake .. -DCMAKE_TOOLCHAIN_FILE=../scripts/arm-none-eabi.cmake \
         -DCMAKE_BUILD_TYPE=Release -DSNX_NODE_ID=0x02
make -j4

# Node 3
mkdir -p ../build_node3 && cd ../build_node3
cmake .. -DCMAKE_TOOLCHAIN_FILE=../scripts/arm-none-eabi.cmake \
         -DCMAKE_BUILD_TYPE=Release -DSNX_NODE_ID=0x03
make -j4
```

### Check Memory Usage

```bash
arm-none-eabi-size --format=berkeley build_node1/SensiNerveX.elf
```

Expected output:
```
   text    data     bss     dec     hex filename
  28400     240   18240   46880    b720 SensiNerveX.elf
```

- `text` = FLASH usage (code + read-only data)
- `data` = initialised variables (counts in both FLASH and SRAM)
- `bss`  = zero-initialised variables (SRAM only)
- CCM SRAM usage (weights): ~2.7 KB

All values should be well within STM32F405 limits:
- FLASH: 1024 KB → using <30 KB = **97% free**
- SRAM1: 112 KB  → using ~20 KB = **82% free**
- CCM:   64 KB   → using ~3 KB  = **95% free**

---

## 6. Flashing All Three Nodes

### Via OpenOCD + ST-Link

Connect ST-Link to the SWD header (SWDIO, SWCLK, GND, 3.3V):

```bash
# Flash Node 1
cd build_node1
make flash
# OR manually:
openocd -f interface/stlink.cfg -f target/stm32f4x.cfg \
  -c "program SensiNerveX.elf verify reset exit"
```

### Via STM32CubeProgrammer (GUI)

1. Open STM32CubeProgrammer
2. Connect via ST-Link (USB)
3. Open `build_node1/SensiNerveX.hex`
4. Click "Download"
5. Repeat for Node 2 and Node 3 with their respective `.hex` files

### Via DFU (USB bootloader on WeAct board)

```bash
# Install dfu-util
sudo apt install dfu-util

# Put board in DFU mode: hold BOOT0 button, press RESET, release RESET, release BOOT0
dfu-util -a 0 -s 0x08000000:leave -D build_node1/SensiNerveX.bin
```

---

## 7. Serial Monitor & Dataset Capture

### Quick Monitor (minicom)

```bash
minicom -D /dev/ttyUSB0 -b 115200
# Press Ctrl+A then O to configure, Ctrl+A then X to exit
```

### Python Monitor with Dataset Capture

```bash
# Start monitoring Node 1 (PA2/PA3 → USB-UART → /dev/ttyUSB0)
python3 tools/python/snx_monitor.py \
    --port /dev/ttyUSB0 \
    --baud 115200 \
    --dataset ./dataset/node1 \
    --node 1

# With live plot
python3 tools/python/snx_monitor.py \
    --port /dev/ttyUSB0 --plot
```

### Expected Boot Output

```
╔══════════════════════════════════════════════════════════╗
║          SensiNerveX v2.0  –  Federated Vibration AI    ║
║          STM32F405RGT6 @ 168 MHz  |  Bare-Metal C       ║
╠══════════════════════════════════════════════════════════╣
║  Node ID : 0x01                                         ║
║  Version : 2.0.0                                       ║
...

[BOOT] Initialising MPU-6050...
[MPU] WHO_AM_I=0x68 OK
[BOOT] Calibrating MPU-6050 (keep STILL for 2s)...
[MPU] Cal offsets: ax=12 ay=-8 az=204 gx=3 gy=-1 gz=2
[BOOT] Mounting SD card...
[SD] Init OK. Type=4 (4=SDHC)
[SD] Storage ready. Directory /snx created.
[BOOT] Initialising MLP...
[MLP] Xavier init done. W1 limit=0.3780 W2 limit=0.5477
[MLP] Weights: min=-0.3748 max=0.3751 mean=0.0012 valid=1
[FED] Federation init. Node 0x01 on UART3
[TIM2] 1 kHz sample timer running
[FSM] IDLE → COLLECT (ts=2134)
[BOOT] SensiNerveX v2.0 fully operational.

# Then raw IMU data starts streaming at 1 kHz:
2134,1024,-512,16100,12,-8,3,2180
2135,1036,-508,16088,14,-7,2,2181
...

# Every 512ms (one window), inference results appear:
[INF]  ts=2646 | N=0.3333 I=0.3333 B=0.3334 | PRED=BEARING_FAULT (33.3%) |████|
[FEAT] 2646 | RMS=0.0623,0.0341,0.9812 | ...
```

---

## 8. First Boot Procedure

**Follow this sequence on first power-up:**

1. **Power on with sensor stationary** (flat, level surface)
2. Watch serial output – calibration happens automatically over 2 seconds
3. After calibration, raw IMU data streams at 1 kHz
4. MLP starts with Xavier init → all classes ~33.3% (expected, not a bug)
5. Supervisor enters COLLECT state and begins processing windows

**Normal is softmax ≈ 0.333 before training. This is correct Xavier initialisation.**

---

## 9. Pre-Training (Commissioning)

The autonomous labelling system requires a **minimally trained model** to
distinguish conditions. Bootstrap with known data:

### Step 1: Collect Normal Condition Data

```bash
# Run machine in normal operating condition
# Let snx_monitor.py run for ~5 minutes, capturing:
#   - dataset/node1/raw_imu_node1_TIMESTAMP.csv
#   - dataset/node1/features_node1_TIMESTAMP.csv
```

### Step 2: Collect Fault Condition Data

```bash
# Simulate imbalance (attach small weight to rotating shaft)
# Or use a shaker table at known frequencies
# Capture another 5 minutes
```

### Step 3: Label and Pre-train (Python)

```python
# tools/python/pretrain.py (example script)
import numpy as np
import pandas as pd

# Load features
feat_normal   = pd.read_csv("dataset/node1/features_normal.csv")
feat_imbal    = pd.read_csv("dataset/node1/features_imbalance.csv")

# Create training set (label 0=Normal, 1=Imbalance)
# Upload training CSV to SD card:
#   /snx/pretrain.csv  format: same as features.csv
# Then press USER BUTTON (PA0) to trigger manual training load
```

**Alternatively:** Use the SD card to load pre-labelled weights:
1. Train on PC using the Python port of the MLP (`tools/python/mlp_train.py`)
2. Export weights as binary using the same format as `Storage_Save_Weights()`
3. Copy `weights.bin` to `/snx/weights.bin` on SD card
4. On next boot, the firmware will auto-load them

---

## 10. Federation Bus Wiring

### Option A: Direct UART (≤50 cm, 3 nodes in ring)

```
Node1.PB10(TX3) ──────────── Node2.PB11(RX3)
Node2.PB10(TX3) ──────────── Node3.PB11(RX3)
Node3.PB10(TX3) ──────────── Node1.PB11(RX3)
All GNDs connected together
```

Note: This is a ring topology. Each node can talk directly to its neighbor.
For full broadcast (all-to-all), use the RS-485 option.

### Option B: RS-485 Star via Raspberry Pi

```
Node1 UART3 → MAX485 → twisted pair ┐
Node2 UART3 → MAX485 → twisted pair ├── RS-485 bus
Node3 UART3 → MAX485 → twisted pair ┘
                                       RPi4 MAX485 → ttyUSB*
```

Run `snx_fedavg_server.py` on the Pi for centralised aggregation.

### Testing Federation

```bash
# On Pi, start fed server watching Node1 and Node2 ports:
python3 tools/python/snx_fedavg_server.py \
    --ports /dev/ttyUSB1 /dev/ttyUSB2 \
    --min-nodes 2

# Watch serial output for:
# [FED] Broadcasting weights (227 params, 908 bytes)
# [FED] Received weights from node 0x02 (2 peers total)
# [FED] FedAvg complete: aggregated 2 peers
```

---

## 11. Python Tools Setup

```bash
# Install dependencies
pip3 install pyserial matplotlib numpy pandas rich flask

# Monitor + capture (Node 1)
python3 tools/python/snx_monitor.py --port /dev/ttyUSB0

# FedAvg server (2+ nodes on USB ports)
python3 tools/python/snx_fedavg_server.py \
    --ports /dev/ttyUSB1 /dev/ttyUSB2 /dev/ttyUSB3 \
    --min-nodes 2 \
    --log-dir ./fed_logs

# Identify serial ports (Linux)
ls /dev/ttyUSB* /dev/ttyACM*
# Identify (Mac)
ls /dev/tty.usbserial* /dev/cu.usbserial*
# Identify (Windows)
# Check Device Manager → Ports (COM & LPT)
```

---

## 12. SD Card Preparation

```bash
# Linux: Format as FAT32 (the firmware can also format, but this is safer)
sudo mkfs.vfat -F 32 -n SENSINERVEX /dev/sdX1

# Create directory structure (optional – firmware creates /snx automatically)
mkdir -p /media/user/SENSINERVEX/snx/

# To pre-load weights (if you have them from pre-training):
cp weights.bin /media/user/SENSINERVEX/snx/weights.bin

sudo umount /media/user/SENSINERVEX
```

**SD Card Files after first boot:**
```
/snx/
  weights.bin      ← MLP weights (908 bytes + 16-byte header + 2-byte CRC)
  raw_vib.csv      ← Raw IMU data (open dataset) – can grow large!
  features.csv     ← Feature vectors per window
  training.csv     ← Training epoch log
  system.log       ← System events
  federation.log   ← Federation events
```

**Note:** `raw_vib.csv` at 1 kHz generates ~90 MB/hour.
Use a 16–32 GB card. The firmware writes in buffered 100-sample chunks (100 ms).

---

## 13. Debugging Tips

### I2C Not Working
```
[MPU] I2C comm failed!
```
- Check pull-up resistors (4.7 kΩ to 3.3V on SCL and SDA)
- Verify AD0 pin is connected to GND (not floating)
- Use a logic analyser to verify I2C waveforms on PB6/PB7
- Try lowering to standard mode: change `I2C1_Init(I2C_SPEED_FAST)` to `I2C_SPEED_STANDARD`

### SD Card Not Mounting
```
[SD] CMD0 failed: 0xFF
```
- Check SPI wiring (especially MISO – easy to swap with MOSI)
- Verify SD card is formatted FAT32 (not exFAT)
- Use a scope to check CLK signal on PA5 (should be ~328 kHz during init)
- Try a different SD card – some cards need longer init sequences

### Weights Showing NaN
```
[MLP] Weights contain NaN/Inf!
```
- Learning rate too high → reduce `MLP_LEARNING_RATE` in `snx_config.h`
- Abnormally large feature values → check sensor calibration
- Firmware will auto-reinit Xavier and log the event

### HardFault (SOS LED pattern)
- Almost always a stack overflow or null pointer
- Enable fault handlers by adding `-DDEBUG` to build
- Connect GDB: `arm-none-eabi-gdb build_node1/SensiNerveX.elf`
  then `target remote :3333` (after starting OpenOCD)
- Read CFSR/HFSR/BFAR registers for fault details

### Clock Verification
```bash
# With a logic analyser on PA2 (UART2 TX), verify baud rate:
# At 115200 baud, each bit is 1/115200 = 8.68 µs
# If it reads ~24 µs, PLL is running at 72 MHz (wrong APB config)
```

---

## 14. Open Dataset Collection Protocol

For the research paper dataset:

### Label Taxonomy
| Label | Class          | Machine State                          |
|-------|----------------|----------------------------------------|
| 0     | NORMAL         | Healthy baseline operation             |
| 1     | IMBALANCE      | Mass imbalance on rotating shaft       |
| 2     | BEARING_FAULT  | Outer/inner race bearing defect        |

### Collection Protocol
1. **Duration:** ≥10 minutes per class per node
2. **Speed:** Constant RPM (document exactly – e.g. 1500 RPM)
3. **Load:** Document operating load (e.g. 50% rated torque)
4. **Sensor placement:** Bearing housing, radial direction
5. **Capture:** Use `snx_monitor.py` with `--dataset` flag

### Dataset Files for Publication
The `raw_vib.csv` files are your primary dataset:
```
ts_ms, ax_raw, ay_raw, az_raw, gx_raw, gy_raw, gz_raw, temp_raw
```
Convert to SI units for paper (provided in `snx_monitor.py` automatically):
```
ax_g = ax_raw / 16384.0  (for ±2g range)
```

### Repository Structure for Dataset Release
```
dataset/
  README.md           ← Describe machine, RPM, conditions
  node1/
    normal/           ← 10+ minutes per condition
    imbalance/
    bearing_fault/
  node2/
    ...
  metadata.json       ← Sensor spec, board version, conditions
```

---

## 15. Memory Map & Resource Usage

```
STM32F405RGT6 Memory Allocation:
─────────────────────────────────
FLASH (1024 KB @ 0x08000000):
  Vector table:     0x400  (1 KB)
  Code + rodata:   ~28 KB
  CCM init data:   ~3 KB  (weight init values)
  Available:       ~992 KB (97% free)

SRAM1 (112 KB @ 0x20000000):
  Stack:            8 KB   (at top)
  Heap:             4 KB
  .data:           ~1 KB
  .bss:           ~16 KB  (including sample ring buffers)
  FatFS work buf:  ~8 KB
  Available:       ~75 KB

SRAM2 (16 KB @ 0x2001C000):
  .sram2 section:  ~12 KB  (window buffers, label ring buffer)
  Available:        ~4 KB

CCM SRAM (64 KB @ 0x10000000):
  MLP weights:      908 B  (227 × float32)
  MLP momentum:     908 B
  Available:       ~62 KB  (room for 15,000+ more params if needed)

Interrupt Priorities:
  TIM2 (1 kHz sampler):   Priority 2  (highest user ISR)
  USART2/3 (federation):  Priority 5
  SysTick (1 ms tick):    Priority 15 (lowest)

Timing Budget (per 512-sample window = 512 ms):
  Feature extraction:  ~3 ms
  MLP inference:       ~0.5 ms
  UART telemetry:      ~2 ms
  SD write (flush):    ~5 ms (every 100 samples)
  Training (5 epochs): ~3.5 ms (when triggered)
  Total active CPU:    ~14 ms / 512 ms = 2.7% CPU
```

---

## 16. Scaling & Future Hardware

### Adding More Nodes
- Change `FED_MAX_NODES` in `snx_config.h`
- Each new node gets a unique `SNX_NODE_ID`
- UART3 bus supports up to 32 nodes with RS-485

### Adding LoRa (SX1278) Back
- Replace UART3 federation in `federation.c` with SX1278 SPI driver
- Keep the same frame format (binary + CRC-16)
- Use `FED_UART_TIMEOUT_MS = 5000` for LoRa's longer latency

### Larger MLP
- Current: 10→16→3 (227 params, 908 bytes CCM)
- Scalable to: 10→32→16→3 (707 params, 2.8 KB CCM) – still fits in CCM
- For 10→64→32→3: 3,043 params = 12.2 KB CCM – fits with room to spare
- Update `MLP_HIDDEN_SIZE`, `MLP_TOTAL_PARAMS` in `snx_config.h`

### Adding CMSIS-DSP FFT
```cmake
# Add to CMakeLists.txt:
target_link_libraries(SensiNerveX.elf
    ${CMAKE_SOURCE_DIR}/lib/CMSIS_DSP/libarm_cortexM4lf_math.a)
target_compile_definitions(SensiNerveX.elf PRIVATE ARM_MATH_CM4 __FPU_PRESENT=1)
```
Then replace the Goertzel estimator in `features.c` with `arm_rfft_fast_f32`.

### Product Enclosure Considerations
- Operating temperature: STM32F405 rated -40°C to +85°C
- MPU-6050: -40°C to +85°C
- Use conformal coating for moisture protection
- Consider BGA MPU-6500 or ICM-42688-P for higher accuracy

---

*SensiNerveX v2.0 – Research codebase for autonomous federated vibration intelligence*
*IEEE publication target: IEEE Sensors Journal / IEEE Internet of Things Journal*
