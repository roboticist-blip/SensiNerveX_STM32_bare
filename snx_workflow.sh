#!/usr/bin/env bash
set -Eeuo pipefail

PROJECT_NAME="SensiNerveX"
DEFAULT_NODE_ID="0x01"
DEFAULT_NODE_NUM="1"
DEFAULT_PORT="/dev/ttyUSB0"
DEFAULT_BAUD="115200"
DEFAULT_BUILD_DIR="build_node1"
DEFAULT_DATASET_DIR="./dataset"

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

BLUE=$'\033[1;34m'
GREEN=$'\033[1;32m'
YELLOW=$'\033[1;33m'
RED=$'\033[1;31m'
BOLD=$'\033[1m'
RESET=$'\033[0m'

log() { printf "${BLUE}[SNX]${RESET} %s\n" "$*"; }
ok() { printf "${GREEN}[OK]${RESET} %s\n" "$*"; }
warn() { printf "${YELLOW}[WARN]${RESET} %s\n" "$*"; }
fail() { printf "${RED}[ERROR]${RESET} %s\n" "$*" >&2; exit 1; }

usage() {
    cat <<EOF
${BOLD}${PROJECT_NAME} bench workflow${RESET}

Usage:
  ./snx_workflow.sh <command> [options]

Core commands:
  deps                         Check required tools and Python packages
  build [node_id]              Configure and build firmware, default ${DEFAULT_NODE_ID}
  flash                        Upload existing build to board via ST-Link/OpenOCD
  build-flash [node_id]        Build and flash in one command
  monitor [port]               Open monitor without choosing a class
  plot [port]                  Open monitor with live plot

Dataset commands:
  collect <class> [port]       Capture labelled-condition data
                               class: normal | imbalance | bearing_fault
  collect-all [port]           Guided capture sequence for all 3 classes

SD card commands:
  sd-list                      List likely removable block devices
  sd-prepare <partition>       Format FAT32 and create /snx
                               example: ./snx_workflow.sh sd-prepare /dev/sdb1
  sd-copy-weights <partition> <weights.bin>
                               Copy trained weights to SD as /snx/weights.bin

Utility commands:
  ports                        Show likely serial ports
  status                       Print firmware, FatFS, and dataset status
  clean                        Remove build directories
  help                         Show this help

Examples:
  ./snx_workflow.sh deps
  ./snx_workflow.sh build-flash 0x01
  ./snx_workflow.sh collect normal /dev/ttyUSB0
  ./snx_workflow.sh collect imbalance /dev/ttyUSB0
  ./snx_workflow.sh collect bearing_fault /dev/ttyUSB0
  ./snx_workflow.sh plot /dev/ttyUSB0
  ./snx_workflow.sh sd-prepare /dev/sdb1
  ./snx_workflow.sh sd-copy-weights /dev/sdb1 ./weights.bin

Important:
  The current firmware does not implement manual class/mode commands over serial.
  Use this script to collect labelled datasets by condition, then train/export a
  compatible weights.bin separately and copy it to the SD card.
EOF
}

require_project_root() {
    [[ -f "${ROOT_DIR}/CMakeLists.txt" ]] || fail "Run this script from the project folder."
    cd "${ROOT_DIR}"
}

require_cmd() {
    command -v "$1" >/dev/null 2>&1 || return 1
}

check_deps() {
    require_project_root
    log "Checking build, flash, serial, and Python dependencies..."

    local missing=0
    for cmd in cmake make arm-none-eabi-gcc arm-none-eabi-objcopy arm-none-eabi-size openocd python3; do
        if require_cmd "${cmd}"; then
            ok "${cmd} found"
        else
            warn "${cmd} missing"
            missing=1
        fi
    done

    if python3 - <<'PY' >/dev/null 2>&1
import serial, matplotlib, numpy, rich
PY
    then
        ok "Python packages found: pyserial matplotlib numpy rich"
    else
        warn "Some Python packages are missing."
        printf "Install them with:\n  pip3 install pyserial matplotlib numpy pandas rich flask\n"
        missing=1
    fi

    if [[ -f "fs/fatfs/ff.c" && -f "fs/fatfs/ff.h" && -f "fs/fatfs/diskio.h" && -f "fs/fatfs/ffunicode.c" ]]; then
        ok "FatFS build files are present"
    else
        warn "FatFS files are incomplete under fs/fatfs"
        missing=1
    fi

    [[ "${missing}" -eq 0 ]] || fail "Dependency check found issues. Fix warnings above and retry."
    ok "All required dependencies look ready."
}

build_firmware() {
    require_project_root
    local node_id="${1:-${DEFAULT_NODE_ID}}"
    local build_dir="${DEFAULT_BUILD_DIR}"

    if [[ "${node_id}" =~ ^0x0?([1-9][0-9A-Fa-f]*)$ ]]; then
        local node_dec=$((node_id))
        build_dir="build_node${node_dec}"
    fi

    log "Configuring firmware for Node ID ${node_id} in ${build_dir}..."
    cmake -S . -B "${build_dir}" \
        -DCMAKE_TOOLCHAIN_FILE=scripts/arm-none-eabi.cmake \
        -DCMAKE_BUILD_TYPE=Release \
        -DSNX_NODE_ID="${node_id}"

    log "Building firmware..."
    cmake --build "${build_dir}" -j"$(nproc 2>/dev/null || printf 4)"

    ok "Build complete."
    printf "Artifacts:\n"
    ls -lh "${build_dir}/SensiNerveX.elf" \
           "${build_dir}/SensiNerveX.bin" \
           "${build_dir}/SensiNerveX.hex"
}

flash_firmware() {
    require_project_root
    local build_dir="${1:-${DEFAULT_BUILD_DIR}}"

    [[ -f "${build_dir}/SensiNerveX.elf" ]] || fail "Missing ${build_dir}/SensiNerveX.elf. Run build first."
    require_cmd openocd || fail "openocd not found. Install OpenOCD before flashing."

    log "Flashing ${build_dir}/SensiNerveX.elf via ST-Link..."
    cmake --build "${build_dir}" --target flash
    ok "Flash and verify completed."
}

build_flash() {
    local node_id="${1:-${DEFAULT_NODE_ID}}"
    build_firmware "${node_id}"

    local node_dec=$((node_id))
    flash_firmware "build_node${node_dec}"
}

show_ports() {
    log "Likely serial ports:"
    find /dev -maxdepth 1 \( -name 'ttyUSB*' -o -name 'ttyACM*' -o -name 'tty.usbserial*' -o -name 'cu.usbserial*' \) 2>/dev/null | sort || true
    printf "\nIf nothing appears, check USB-UART wiring/permissions.\n"
}

monitor() {
    require_project_root
    local port="${1:-${DEFAULT_PORT}}"
    local dataset="${2:-./snx_dataset}"
    local node="${3:-${DEFAULT_NODE_NUM}}"
    shift $(( $# > 0 ? 1 : 0 )) || true

    require_cmd python3 || fail "python3 not found."
    log "Opening monitor on ${port} @ ${DEFAULT_BAUD}."
    python3 tools/python/snx_monitor.py \
        --port "${port}" \
        --baud "${DEFAULT_BAUD}" \
        --dataset "${dataset}" \
        --node "${node}" "$@"
}

plot_monitor() {
    local port="${1:-${DEFAULT_PORT}}"
    python3 tools/python/snx_monitor.py \
        --port "${port}" \
        --baud "${DEFAULT_BAUD}" \
        --dataset "./snx_dataset" \
        --node "${DEFAULT_NODE_NUM}" \
        --plot
}

class_to_label() {
    case "$1" in
        normal) printf "0";;
        imbalance) printf "1";;
        bearing_fault) printf "2";;
        *) fail "Unknown class '$1'. Use: normal | imbalance | bearing_fault";;
    esac
}

collect_class() {
    require_project_root
    local class_name="${1:-}"
    local port="${2:-${DEFAULT_PORT}}"
    [[ -n "${class_name}" ]] || fail "Usage: ./snx_workflow.sh collect <normal|imbalance|bearing_fault> [port]"

    local label
    label="$(class_to_label "${class_name}")"
    local out_dir="${DEFAULT_DATASET_DIR}/node${DEFAULT_NODE_NUM}/${class_name}"

    mkdir -p "${out_dir}"
    printf "\n${BOLD}Capture condition: ${class_name}${RESET}\n"
    printf "Ground-truth label: %s\n" "${label}"
    printf "Output folder     : %s\n" "${out_dir}"
    printf "\nBefore continuing:\n"
    printf "  1. Wire USB-UART: PA2->RX, PA3->TX, GND->GND.\n"
    printf "  2. Keep MPU still during board boot/calibration.\n"
    printf "  3. Put the machine in the '${class_name}' condition.\n"
    printf "  4. Ignore firmware predicted labels while the model is untrained.\n"
    printf "\nPress Enter to start capture. Stop with Ctrl+C when enough data is collected."
    read -r _

    python3 tools/python/snx_monitor.py \
        --port "${port}" \
        --baud "${DEFAULT_BAUD}" \
        --dataset "${out_dir}" \
        --node "${DEFAULT_NODE_NUM}"
}

collect_all() {
    local port="${1:-${DEFAULT_PORT}}"
    for class_name in normal imbalance bearing_fault; do
        collect_class "${class_name}" "${port}"
        printf "\n${YELLOW}Next condition will be captured after you restart this command section.${RESET}\n"
        printf "Press Enter to continue to the next class, or Ctrl+C to stop."
        read -r _
    done
}

sd_list() {
    log "Block devices:"
    lsblk -o NAME,SIZE,TYPE,FSTYPE,LABEL,MOUNTPOINTS,MODEL
    printf "\nUse the partition path, for example /dev/sdb1, not the whole disk /dev/sdb.\n"
}

confirm_dangerous_partition() {
    local part="$1"
    [[ -b "${part}" ]] || fail "${part} is not a block device."
    printf "${RED}This will format ${part} as FAT32 and erase its contents.${RESET}\n"
    lsblk -o NAME,SIZE,TYPE,FSTYPE,LABEL,MOUNTPOINTS "${part}" || true
    printf "Type FORMAT to continue: "
    read -r answer
    [[ "${answer}" == "FORMAT" ]] || fail "Cancelled."
}

sd_prepare() {
    local part="${1:-}"
    [[ -n "${part}" ]] || fail "Usage: ./snx_workflow.sh sd-prepare /dev/sdX1"
    require_cmd mkfs.vfat || fail "mkfs.vfat missing. Install dosfstools."
    confirm_dangerous_partition "${part}"

    log "Unmounting ${part} if mounted..."
    sudo umount "${part}" 2>/dev/null || true

    log "Formatting ${part} as FAT32 label SENSINERVEX..."
    sudo mkfs.vfat -F 32 -n SENSINERVEX "${part}"

    local mount_dir
    mount_dir="$(mktemp -d)"
    log "Mounting ${part} at ${mount_dir}..."
    sudo mount "${part}" "${mount_dir}"
    sudo mkdir -p "${mount_dir}/snx"
    sync
    sudo umount "${mount_dir}"
    rmdir "${mount_dir}"
    ok "SD prepared. Insert it into the board and reboot."
}

sd_copy_weights() {
    local part="${1:-}"
    local weights="${2:-}"
    [[ -n "${part}" && -n "${weights}" ]] || fail "Usage: ./snx_workflow.sh sd-copy-weights /dev/sdX1 ./weights.bin"
    [[ -b "${part}" ]] || fail "${part} is not a block device."
    [[ -f "${weights}" ]] || fail "${weights} not found."

    local mount_dir
    mount_dir="$(mktemp -d)"
    sudo umount "${part}" 2>/dev/null || true
    sudo mount "${part}" "${mount_dir}"
    sudo mkdir -p "${mount_dir}/snx"
    sudo cp "${weights}" "${mount_dir}/snx/weights.bin"
    sync
    sudo umount "${mount_dir}"
    rmdir "${mount_dir}"
    ok "Copied ${weights} to /snx/weights.bin on ${part}."
}

status_report() {
    require_project_root
    printf "${BOLD}Project:${RESET} %s\n" "${ROOT_DIR}"
    printf "${BOLD}Firmware files:${RESET}\n"
    for f in CMakeLists.txt src/main.c src/supervisor.c inc/snx_config.h tools/python/snx_monitor.py; do
        [[ -f "${f}" ]] && printf "  OK  %s\n" "${f}" || printf "  MISS %s\n" "${f}"
    done

    printf "\n${BOLD}FatFS:${RESET}\n"
    for f in ff.c ff.h diskio.h ffconf.h ffsystem.c ffunicode.c; do
        [[ -f "fs/fatfs/${f}" ]] && printf "  OK  fs/fatfs/%s\n" "${f}" || printf "  MISS fs/fatfs/%s\n" "${f}"
    done

    printf "\n${BOLD}Build artifacts:${RESET}\n"
    find . -maxdepth 2 -type f \( -name 'SensiNerveX.elf' -o -name 'SensiNerveX.bin' -o -name 'SensiNerveX.hex' \) -print | sort || true

    printf "\n${BOLD}Dataset folders:${RESET}\n"
    find "${DEFAULT_DATASET_DIR}" -maxdepth 3 -type d 2>/dev/null | sort || printf "  No dataset folder yet.\n"

    printf "\n${BOLD}Training note:${RESET}\n"
    printf "  This repo currently has no implemented pretrain.py/mlp_train.py/manual PA0 training flow.\n"
    printf "  Collect labelled feature CSVs first, then train/export weights.bin separately.\n"
}

clean_builds() {
    require_project_root
    log "Removing build directories..."
    rm -rf build build_node* build_check
    ok "Clean complete."
}

interactive_menu() {
    while true; do
        cat <<EOF

${BOLD}${PROJECT_NAME} Workflow Menu${RESET}
  1. Check dependencies
  2. Build firmware
  3. Build and flash firmware
  4. Monitor serial
  5. Live plot monitor
  6. Collect NORMAL data
  7. Collect IMBALANCE data
  8. Collect BEARING_FAULT data
  9. List serial ports
 10. Prepare SD card
 11. Copy weights.bin to SD
 12. Status report
 13. Clean builds
  0. Exit
EOF
        printf "Choose an option: "
        read -r choice
        case "${choice}" in
            1) check_deps;;
            2) printf "Node ID [${DEFAULT_NODE_ID}]: "; read -r n; build_firmware "${n:-${DEFAULT_NODE_ID}}";;
            3) printf "Node ID [${DEFAULT_NODE_ID}]: "; read -r n; build_flash "${n:-${DEFAULT_NODE_ID}}";;
            4) printf "Serial port [${DEFAULT_PORT}]: "; read -r p; monitor "${p:-${DEFAULT_PORT}}";;
            5) printf "Serial port [${DEFAULT_PORT}]: "; read -r p; plot_monitor "${p:-${DEFAULT_PORT}}";;
            6) printf "Serial port [${DEFAULT_PORT}]: "; read -r p; collect_class normal "${p:-${DEFAULT_PORT}}";;
            7) printf "Serial port [${DEFAULT_PORT}]: "; read -r p; collect_class imbalance "${p:-${DEFAULT_PORT}}";;
            8) printf "Serial port [${DEFAULT_PORT}]: "; read -r p; collect_class bearing_fault "${p:-${DEFAULT_PORT}}";;
            9) show_ports;;
            10) sd_list; printf "Partition to format, example /dev/sdb1: "; read -r part; sd_prepare "${part}";;
            11) sd_list; printf "Partition, example /dev/sdb1: "; read -r part; printf "Path to weights.bin: "; read -r w; sd_copy_weights "${part}" "${w}";;
            12) status_report;;
            13) clean_builds;;
            0) exit 0;;
            *) warn "Invalid option.";;
        esac
    done
}

main() {
    require_project_root
    local cmd="${1:-menu}"
    shift || true

    case "${cmd}" in
        deps) check_deps "$@";;
        build) build_firmware "$@";;
        flash) flash_firmware "$@";;
        build-flash) build_flash "$@";;
        monitor) monitor "$@";;
        plot) plot_monitor "$@";;
        collect) collect_class "$@";;
        collect-all) collect_all "$@";;
        sd-list) sd_list "$@";;
        sd-prepare) sd_prepare "$@";;
        sd-copy-weights) sd_copy_weights "$@";;
        ports) show_ports "$@";;
        status) status_report "$@";;
        clean) clean_builds "$@";;
        menu) interactive_menu;;
        help|-h|--help) usage;;
        *) usage; fail "Unknown command: ${cmd}";;
    esac
}

main "$@"
