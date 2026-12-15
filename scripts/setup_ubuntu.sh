#!/usr/bin/env bash
# Installs everything needed to build and flash SoVa DigiFrame on Ubuntu
# (22.04 or newer; Debian works too).
#
#   1. Host packages with apt (Zephyr's list: CMake, Ninja, gperf, dtc,
#      Python, ...), and SEGGER J-Link from segger.com.
#   2. A west workspace in the folder that contains this repository:
#      Python venv, west, Zephyr v4.5.0 and its modules, Zephyr's Python
#      packages, and the Zephyr SDK's ARM toolchain.
#   3. firmware/include/secrets.h from the example, if you have none yet.
#   4. Your user in the "dialout" group, for the J-Link serial port.
#
# Safe to run again: every step checks first and skips what is done.
#
# Usage:
#   bash scripts/setup_ubuntu.sh             # everything
#   bash scripts/setup_ubuntu.sh --no-jlink  # skip the J-Link download
#   bash scripts/setup_ubuntu.sh --build     # also build the dual-core firmware
set -euo pipefail

INSTALL_JLINK=1
BUILD=0
for arg in "$@"; do
    case "$arg" in
        --no-jlink) INSTALL_JLINK=0 ;;
        --build)    BUILD=1 ;;
        -h|--help)  sed -n '2,20p' "$0"; exit 0 ;;
        *) echo "Unknown option: $arg (see --help)"; exit 1 ;;
    esac
done

REPO=$(cd "$(dirname "$0")/.." && pwd)
WORKSPACE=$(dirname "$REPO")
REPO_NAME=$(basename "$REPO")
VENV="$WORKSPACE/.venv"
BOARD=ek_ra8d2/r7ka8d2kflcac/cm85

step() { printf '\n\033[36m==> %s\033[0m\n' "$*"; }
note() { printf '    %s\n' "$*"; }
warn() { printf '\033[33mWARNING: %s\033[0m\n' "$*"; }

echo "SoVa DigiFrame setup"
note "Repository: $REPO"
note "Workspace:  $WORKSPACE  (zephyr/, modules/, .venv/ and .west/ go here)"

SUDO=""
if [ "$(id -u)" -ne 0 ]; then SUDO=sudo; fi

# ------------------------------------------------------------ 1. packages
step "Host packages (apt)"
$SUDO apt-get update
$SUDO apt-get install -y --no-install-recommends \
    git cmake ninja-build gperf ccache dfu-util device-tree-compiler wget curl \
    python3-dev python3-pip python3-venv python3-setuptools python3-tk python3-wheel \
    xz-utils file make gcc g++ libmagic1

cmake_version=$(cmake --version | head -1 | awk '{print $3}')
if [ "$(printf '%s\n3.20.0\n' "$cmake_version" | sort -V | head -1)" != "3.20.0" ]; then
    warn "CMake $cmake_version is older than 3.20 (Zephyr needs 3.20+). Install a newer one, e.g. 'pip install cmake' in the venv."
fi

if [ "$INSTALL_JLINK" -eq 1 ]; then
    step "SEGGER J-Link"
    if command -v JLinkExe >/dev/null 2>&1; then
        note "Already installed: $(command -v JLinkExe)"
    else
        case "$(uname -m)" in
            x86_64)  jlink_deb=JLink_Linux_x86_64.deb ;;
            aarch64) jlink_deb=JLink_Linux_arm64.deb ;;
            *) jlink_deb="" ;;
        esac
        if [ -z "$jlink_deb" ]; then
            warn "No J-Link package for $(uname -m); install it from https://www.segger.com/downloads/jlink/"
        else
            note "Downloading $jlink_deb (this accepts SEGGER's J-Link license, see segger.com)"
            tmp=$(mktemp -d)
            wget -q --post-data "accept_license_agreement=accepted&submit=Download+software" \
                 -O "$tmp/$jlink_deb" "https://www.segger.com/downloads/jlink/$jlink_deb"
            $SUDO apt-get install -y "$tmp/$jlink_deb"
            rm -rf "$tmp"
        fi
    fi
fi

# ----------------------------------------------------------- 2. workspace
step "Python virtual environment ($VENV)"
if [ ! -x "$VENV/bin/python" ]; then
    python3 -m venv "$VENV"
else
    note "Already there"
fi
# shellcheck disable=SC1091
. "$VENV/bin/activate"
python -m pip install --quiet --upgrade pip
python -m pip install --quiet west

step "West workspace and Zephyr v4.5.0"
cd "$WORKSPACE"
if [ ! -d .west ]; then
    west init -l "$REPO_NAME"
else
    note "Workspace already initialised"
fi
note "west update (the first run downloads Zephyr and the Renesas HAL, a few minutes) ..."
west update

step "Zephyr's Python packages"
# Before `west zephyr-export`, which needs some of them.
python -m pip install --quiet -r "$WORKSPACE/zephyr/scripts/requirements.txt"
west zephyr-export

step "Zephyr SDK (ARM toolchain only)"
sdk=""
for d in "$HOME"/zephyr-sdk-*; do
    if [ -x "$d/gnu/arm-zephyr-eabi/bin/arm-zephyr-eabi-gcc" ]; then sdk=$d; break; fi
done
if [ -n "$sdk" ]; then
    note "Already installed: $sdk"
else
    (cd "$WORKSPACE/zephyr" && west sdk install -t arm-zephyr-eabi)
fi

# ------------------------------------------------------------- 3. secrets
step "Credentials (firmware/include/secrets.h)"
secrets="$REPO/firmware/include/secrets.h"
if [ -f "$secrets" ]; then
    note "Already there; not touched"
else
    cp "$REPO/firmware/include/secrets.example.h" "$secrets"
    warn "Created $secrets from the example. Put your Wi-Fi, Telegram and Firebase values in it before flashing."
fi

# ---------------------------------------------------------- 4. serial port
step "Serial port access"
if id -nG "$USER" | grep -qw dialout; then
    note "$USER is already in the dialout group"
else
    $SUDO usermod -aG dialout "$USER"
    warn "Added $USER to the dialout group. Log out and back in once before opening /dev/ttyACM0."
fi

# --------------------------------------------------------------- 5. build
if [ "$BUILD" -eq 1 ]; then
    step "Building the dual-core firmware"
    west build --sysbuild -p auto -d build -b "$BOARD" "$REPO_NAME/firmware"
fi

printf '\n\033[32mDone.\033[0m\n'
cat <<EOF

Every new terminal:
    cd $WORKSPACE
    source .venv/bin/activate

Build and flash (dual core: display on the M85, network on the M33):
    west build --sysbuild -d build -b $BOARD $REPO_NAME/firmware
    west flash -d build

Single core instead (everything on the M85):
    west build -d build-single -b $BOARD $REPO_NAME/firmware
    west flash -d build-single

Serial log (J-Link virtual COM port, 115200 baud):
    python -m serial.tools.miniterm /dev/ttyACM0 115200
EOF
