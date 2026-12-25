# SoVa DigiFrame

A 64x64 LED matrix clock on a **Renesas EK-RA8D2** running **Zephyr**. Four 32x32 HUB75 panels are driven by one
MikroE Matrix RGB Click (FT900). It shows the time, the weather with the real moon phase, air quality, a
full-screen message, animated pictures (a beating heart, two owls, flowers, a rainbow, a starry night) and a
birthday screen. Two owls in love live on the clock screen; they wear scarves when it is cold and go to sleep at night. You can change it from **Telegram** or from the **Рамка** tab of the
SoVa Android app, over Wi-Fi.

![Weather screens](docs/previews/weather_gallery.png)

![The two owls: asleep at night, with scarves in the cold](docs/previews/owl_moods.png)

![Pictures](docs/previews/pictures.png)

![Messages](docs/previews/messages.png)

This is a port of my NECTO Studio project for the Clicker 4 for STM32G4. The drawing code is the same; the platform
layer, the networking and the threading are new.

## Hardware

| Part | Notes |
|---|---|
| Renesas EK-RA8D2 (R7KA8D2KFLCAC, Cortex-M85) | Zephyr target `ek_ra8d2/r7ka8d2kflcac/cm85` |
| MikroE Click Shield for Arduino UNO, v101 (level-shifted) | On the board's Arduino header. Gives two mikroBUS sockets. Set both VIO switches to **3V3** |
| WiFi ESP Click (ESP-WROOM-02, ESP-AT firmware) | Shield **socket 1** |
| Matrix RGB Click (FT900) | Shield **socket 2** |
| 4 × 32x32 HUB75 panels + 5 V supply | Chained to the Matrix RGB Click in the 4S 64x64 pattern |

**Board switches:** set **SW4-3 ON** (Octo-SPI off) and **SW4-4 ON** (Arduino and mikroBUS on). The Arduino pins
share lines with the Octo-SPI flash, so the overlay also disables `ospi0`.

### Wiring

The shield does the wiring. This table only shows which pin is which (from the EK-RA8D2 user's manual, Table 20, and
the v101 shield schematic). Only socket 1 has its UART on D0/D1, the RA8D2's SCI7. Socket 2's UART is on D4/D5, so the
ESP must be in socket 1. The older shield (MIKROE-1581, Zephyr's `arduino_uno_click`) is wired differently and needs
other pins in the overlay.

| Signal | Socket | Arduino | RA8D2 | Use |
|---|---|---|---|---|
| UART RX / TX | 1 | D0 / D1 | P808 / P809 | SCI7 (`uart7`) → ESP |
| RST | 1 | D2 | P011 | ESP reset |
| CS | 1 | D10 | P103 | ESP enable (CH_PD) |
| SPI SCK / MISO / MOSI | 1+2 | D13 / D12 / D11 | P102 / P100 / P101 | SPI1 → FT900 |
| CS | 2 | D8 | PD01 | Matrix RGB chip select (GPIO) |
| RST | 2 | D3 | P811 | Matrix RGB reset |
| PWM | 2 | D9 | P110 | Matrix RGB SLP (held high) |
| INT | 2 | A2 | P003 | Matrix RGB RDY |

All of it lives in [`firmware/boards/ek_ra8d2_r7ka8d2kflcac_cm85.overlay`](firmware/boards/ek_ra8d2_r7ka8d2kflcac_cm85.overlay).
Panel placement and rotation are set in [`firmware/include/app_config.h`](firmware/include/app_config.h). The
`/geometry` screen shows which panel is which, so you can check the placement.

### Why Wi-Fi and not BLE for the app

The app was going to use the BLE Click from the Renesas smartwatch. But the shield has only two sockets, and both are
already used (the board's own mikroBUS footprint uses the same pins). Wi-Fi was needed anyway for the clock, the
weather and Telegram. So the app talks to the frame through Firestore, and that also works when you are not at home.

## Documentation

| | |
|---|---|
| [**Getting started**](docs/getting-started.md) | Hardware, the setup scripts, `secrets.h`, Firebase, build, flash, serial log, troubleshooting |
| [**How it works**](docs/architecture.md) | Diagrams of the hardware, the two cores, IPC, boot, the pixel pipeline, the network loop, Telegram and the app, time and brightness, the build system |

## Quick start

Put this repository in a folder of its own (it becomes the west workspace), then run the setup script. It installs
the tools, Zephyr v4.5.0, the Zephyr SDK and creates `firmware/include/secrets.h` for you to fill in.

```sh
mkdir zephyr-ws && cd zephyr-ws
git clone https://github.com/IvanRuzavin/SoVa_DigiFrame.git

# Windows (PowerShell)
powershell -ExecutionPolicy Bypass -File SoVa_DigiFrame\scripts\setup_windows.ps1
# Ubuntu
bash SoVa_DigiFrame/scripts/setup_ubuntu.sh
```

Fill in `SoVa_DigiFrame/firmware/include/secrets.h` (Wi-Fi, Telegram, Firebase), then, with the venv active
(`.\.venv\Scripts\Activate.ps1` or `source .venv/bin/activate`):

```sh
west build --sysbuild -d build -b ek_ra8d2/r7ka8d2kflcac/cm85 SoVa_DigiFrame/firmware
west flash -d build
```

### Dual core

The RA8D2 has two cores, and the firmware uses both:

| Core | Image | Does |
|---|---|---|
| Cortex-M85 (boots first, starts the M33) | `firmware/` | Display thread: renders and drives the FT900 (SPI1) |
| Cortex-M33 | `firmware/net_core/` | Network thread: WiFi ESP Click (UART7), SNTP, weather, Telegram, the app |

They talk through Zephyr's IPC service over shared SRAM and the RA8D2's IPC mailboxes; the M33's log is printed
by the M85 on the J-Link serial port with an `m33/` prefix. Without `--sysbuild`, `west build` makes the single-core
firmware instead, with both threads on the M85. Details and diagrams: [docs/architecture.md](docs/architecture.md).

The serial console (the board's J-Link virtual COM port, 115200 baud) shows the log: Wi-Fi join, time sync,
weather and commands.

## Control

### SoVa app (Рамка tab)

The app writes `digiframe/control` in Firestore. The frame reads it every 2.5 s and applies the command when `seq`
changes. Every minute, and after each command, the frame writes `digiframe/status` (mode, message, picture,
brightness, last applied `seq`, firmware version, and server time as `lastSeen`). The app uses that to show whether the frame is online.

One-time Firebase setup:

1. **Authentication** → add a third Email/Password user for the frame. Put its email and password in `secrets.h`.
2. In the app repo's `firestore.rules`, replace `DIGIFRAME@example.com` with that email, then publish the rules.
   Only the frame may write `status`. Only the two of you may write `control`, and the rules check its fields.
3. Copy the project ID and the Web API key into `secrets.h`. The API key only identifies the project; the rules do the
   access control.

The frame signs in through the Identity Toolkit REST API, keeps the ID token for 50 minutes, and signs in again on a
401/403.

### Telegram

`/clock` `/weather` `/air` `/birthday` `/picture [heart|owls|flowers|rainbow|stars]` `/heart` `/geometry`
`/message TEXT` `/mode 0..6` `/brightness 0..100|auto` `/help`

`/picture` without a name shows the next picture. `/heart` is short for `/picture heart`.

The bot is polled every 6 s. Messages from any other chat are ignored.

## How it works

- **Two threads.** The display thread (priority 7) renders and pushes frames to the FT900. The network thread
  (priority 5) does everything over ESP-AT: SNTP time every 10 min, app polling, the status report, Telegram,
  Open-Meteo weather and air quality, and the Wi-Fi check. A slow HTTPS request never stalls the display. In the
  dual-core build each thread has a core to itself (see above); the network code is the same in both builds
  ([`network.c`](firmware/src/network.c)) and hands its results over through
  [`frame_link.h`](firmware/include/frame_link.h).
- **ESP-AT over UART** at 115200, with RX in an interrupt into an 8 KB ring buffer. TLS runs on the ESP. Requests
  longer than one `AT+CIPSEND` (the Firebase ID token header is about 1 KB) go out in chunks.
- **FT900 handshake.** 100 kHz SPI (1 MHz arrives garbled through the v101 shield's level shifters). After each
  pixel command the driver waits for the FT900 to drop RDY (it took the command), then for RDY to rise again. The
  FT900 needs about 2 ms per pixel, so a few hundred pixels a second go out. If it
  still needs 3 recoveries before a whole frame gets through, the frame switches itself to safe pacing (100 kHz) and
  reports `safePacing` in its status.
- **Animation.** The clock scene loops all the time (the owls look around and blink together, stars twinkle, rain and snow
  fall). It follows the time, not the frame count, so it keeps its speed. Periods are in `app_config.h`.
- **The owls' moods.** The big owl and the slightly smaller one do everything together, with a small heart between
  them. In daytime rain they share an umbrella. From **22:00 to 07:00** they lie down on the branch in nightcaps and
  snore (three z's rise one after another). While it is **colder than 5 °C** outside they wear scarves, awake or
  asleep: aqua and yellow for the big owl, rose and white for the small one. Change the times and temperature in `app_config.h` (`DF64_SLEEP_START_MIN`, `DF64_SLEEP_END_MIN`, `DF64_SCARF_BELOW_X10`).
- **Message.** The text fills the whole frame. It is word-wrapped and drawn as big as it fits: "HI" in two letters
  56 pixels tall, a full 64 characters in eight small lines. Each line has its own colour, and nothing moves.
  Latin and Russian letters work, from Telegram and from the app (shown in capitals); an emoji shows as `?`.
- **Pictures** (screen 5): a beating heart, two owls on a branch with a heart above them, flowers with a butterfly,
  a rainbow, and a starry night with the real moon phase and a shooting star. Each changes only a few LEDs per step;
  the heartbeat moves the heart's outline by one pixel.
- **Brightness schedule.** Every day the FT900 brightness goes to **1 at 21:00** and **4 at 07:00** (raw 0..255
  levels; the LEDs are very bright). A brightness set from the app or Telegram is a percentage of the current level.
  It lasts until the next 21:00 or 07:00 switch, and then the frame goes back to the schedule. Until the time is known
  the frame uses the day level. Change the levels and times in `app_config.h` (`DF64_DAY_BRIGHTNESS`,
  `DF64_NIGHT_BRIGHTNESS`, `DF64_DAY_START_MIN`, `DF64_NIGHT_START_MIN`).
- **Clock.** The time comes from SNTP and runs on the uptime counter between syncs. It uses Belgrade time with EU
  summer time. To move the weather, change the coordinates in `firmware/src/main.c`.

Kconfig options (`firmware/Kconfig`, set them in `prj.conf` or with `-D` on the build line):

| Option | Default |
|---|---|
| `CONFIG_DIGIFRAME_START_MODE` | 0 (clock) |
| `CONFIG_DIGIFRAME_MATRIX_SPI_HZ` / `_PIXEL_GAP_US` (longest wait for RDY to drop) | 100000 / 10000 |
| `CONFIG_DIGIFRAME_SAFE_SPI_HZ` / `_SAFE_PIXEL_GAP_US` | 100000 / 10000 |
| `CONFIG_DIGIFRAME_AUTO_SAFE_PACING` | y |
| `CONFIG_DIGIFRAME_FRAME_MS` / `_FAST_FRAME_MS` | 40 / 120 |
| `CONFIG_DIGIFRAME_WEATHER`, `_TELEGRAM`, `_APP_CONTROL` | y |
| `CONFIG_DIGIFRAME_TELEGRAM_POLL_MS` / `_APP_POLL_MS` | 6000 / 2500 |
| `CONFIG_DIGIFRAME_STATUS_PERIOD_S` | 60 |

## Tests

The rendering, panel mapping, clock/DST, JSON, Telegram and app-protocol code builds on a PC, with the FT900 and the
RTOS mocked:

```sh
sh tests/host/run.sh        # needs cc / gcc / clang
```

CI ([`.github/workflows/build.yml`](.github/workflows/build.yml)) runs the host tests and builds the firmware for the
EK-RA8D2, using `secrets.example.h`.

## Layout

```
firmware/
  boards/      devicetree overlay for the EK-RA8D2 + shield, IPC memory map (dual core)
  include/     app_config.h (panels, brightness), secrets.example.h, headers
  src/         main.c (display thread), network.c (network thread), digiframe64.c (screens),
               matrixrgb.c (FT900 driver), esp_uart.c / esp_at_net.c (Wi-Fi), remote_control.c (app),
               telegram_control.c, weather_data.c, clock.c, json_lite.c,
               frame_ipc_display.c (dual core: M85 side of the IPC link)
  net_core/    dual core: the Cortex-M33 image (frame_link_ipc.c = M33 side of the IPC link)
  sysbuild/    dual core: the M85's extra Kconfig and devicetree
  sysbuild.cmake  dual core: adds the M33 image
scripts/       setup_windows.ps1, setup_ubuntu.sh: install everything
tests/host/    PC tests and mocks
docs/          getting-started.md, architecture.md (diagrams), previews/ (rendered screens)
west.yml       Zephyr v4.5.0 manifest
```

## Credits

The FT900 command layer is based on MikroE's Matrix RGB Click library (`Click.MatrixRgb`, MIT, see [NOTICE](NOTICE)). Weather and air quality
come from [Open-Meteo](https://open-meteo.com).
