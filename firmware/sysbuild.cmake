# SPDX-License-Identifier: Apache-2.0
#
# Dual-core build:
#   west build --sysbuild -b ek_ra8d2/r7ka8d2kflcac/cm85 firmware
#
# Two images:
#   firmware  Cortex-M85, the display. Uses sysbuild/firmware.conf and
#             sysbuild/firmware.overlay on top of its usual configuration.
#   net_core  Cortex-M33, the network (net_core/).
#
# A plain `west build` (without --sysbuild) ignores this file and builds
# the single-core firmware.

ExternalZephyrProject_Add(
  APPLICATION net_core
  SOURCE_DIR ${APP_DIR}/net_core
  BOARD ek_ra8d2/r7ka8d2kflcac/cm33
)

# Flash the M33 first: the M85 is reset after it is flashed, and then
# starts the M33 with its new image.
sysbuild_add_dependencies(FLASH ${DEFAULT_IMAGE} net_core)
