#!/usr/bin/env bash
# -----------------------------------------------------------------------------
#  Builds the dual-core firmware (M85 + M33) and flashes it to the EK-RA8D2
#  over the on-board J-Link.
#
#  Usage:  scripts/flash.sh [--no-build] [--build-only] [--pristine] [WORKSPACE]
#
#    --no-build   flash the last build, do not build again
#    --build-only build, do not flash
#    --pristine   delete the old build first and build from scratch
#    WORKSPACE    the west workspace (the folder with .west/, zephyr/, .venv/)
#
#  Without WORKSPACE it uses $DIGIFRAME_WS, then the folder that contains
#  this repository, then a "zephyr-ws" folder next to that one.
#  The build goes to build/ in this repository.
#  Works on Linux and in Git Bash on Windows.
# -----------------------------------------------------------------------------
set -euo pipefail

BOARD="ek_ra8d2/r7ka8d2kflcac/cm85"
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="$REPO/build"
DO_BUILD=1
DO_FLASH=1
PRISTINE=auto
WS=""

die() { echo "[ERROR] $*" >&2; exit 1; }

while [ $# -gt 0 ]; do
    case "$1" in
        --no-build) DO_BUILD=0 ;;
        --build-only) DO_FLASH=0 ;;
        --pristine) PRISTINE=always ;;
        -h|--help)  echo "Usage: scripts/flash.sh [--no-build] [--build-only] [--pristine] [WORKSPACE]"; exit 0 ;;
        -*)         die "Unknown option: $1" ;;
        *)          WS="$1" ;;
    esac
    shift
done

# ---- find the west workspace
is_ws() { [ -f "$1/.west/config" ]; }
if [ -z "$WS" ] && [ -n "${DIGIFRAME_WS:-}" ]; then WS="$DIGIFRAME_WS"; fi
if [ -z "$WS" ] && is_ws "$REPO/..";           then WS="$REPO/.."; fi
if [ -z "$WS" ] && is_ws "$REPO/../../zephyr-ws"; then WS="$REPO/../../zephyr-ws"; fi
[ -n "$WS" ] || die "No west workspace found. Pass it as an argument or set DIGIFRAME_WS, e.g. scripts/flash.sh ~/zephyr-ws"
is_ws "$WS"  || die "'$WS' is not a west workspace (no .west/config)."
WS="$(cd "$WS" && pwd)"

if   [ -f "$WS/.venv/bin/activate" ];     then ACTIVATE="$WS/.venv/bin/activate"
elif [ -f "$WS/.venv/Scripts/activate" ]; then ACTIVATE="$WS/.venv/Scripts/activate"
else die "No Python venv in $WS/.venv. Run the setup script first."
fi

echo "==> Repository: $REPO"
echo "==> Workspace:  $WS"
echo "==> Build dir:  $BUILD_DIR"

# shellcheck disable=SC1090
source "$ACTIVATE"

# ---- J-Link on the PATH
if ! command -v JLinkExe >/dev/null 2>&1 && ! command -v JLink.exe >/dev/null 2>&1; then
    for d in /opt/SEGGER/JLink* "/c/Program Files/SEGGER/JLink"*; do
        [ -d "$d" ] && PATH="$d:$PATH"
    done
    command -v JLinkExe >/dev/null 2>&1 || command -v JLink.exe >/dev/null 2>&1 \
        || die "J-Link not found. Install SEGGER J-Link or add it to the PATH."
fi

cd "$WS"

if [ "$DO_BUILD" = 1 ]; then
    [ -f "$REPO/firmware/include/secrets.h" ] \
        || die "firmware/include/secrets.h is missing. Copy secrets.example.h and fill it in."
    echo
    echo "==> Building (sysbuild: M85 + M33)"
    west build --sysbuild -p "$PRISTINE" -d "$BUILD_DIR" -b "$BOARD" "$REPO/firmware" \
        || die "Build failed."
else
    [ -f "$BUILD_DIR/build_info.yml" ] || die "No build in $BUILD_DIR. Run without --no-build first."
fi

if [ "$DO_FLASH" = 0 ]; then echo; echo "==> Built, not flashed."; exit 0; fi

echo
echo "==> Flashing (M33 image, then M85 image and reset)"
west flash -d "$BUILD_DIR" || die "Flash failed. Is the board connected over the J-Link USB port?"

echo
echo "==> Done. Serial log: the J-Link CDC UART port (/dev/ttyACM0 on Linux), 115200 baud."
