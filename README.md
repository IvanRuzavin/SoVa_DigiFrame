# SoVa DigiFrame

A 64x64 LED matrix clock on a **Renesas EK-RA8D2** running **Zephyr**. Four 32x32 HUB75 panels are driven by one
MikroE Matrix RGB Click (FT900). It shows the time, the weather with the real moon phase, air quality, a
scrolling message and a few party screens. You can change it from **Telegram** or from the **Рамка** tab of the
SoVa Android app, over Wi-Fi.

![Weather screens](docs/previews/weather_gallery.png)

This is a port of my NECTO Studio project for the Clicker 4 for STM32G4. The drawing code is the same; the platform
layer, the networking and the threading are new.

## Hardware

| Part | Notes |
|---|---|
| Renesas EK-RA8D2 (R7KA8D2KFLCAC, Cortex-M85) | Zephyr target `ek_ra8d2/r7ka8d2kflcac/cm85` |
| MikroE Arduino UNO Click Shield (MIKROE-1581) | On the board's Arduino header. Gives two mikroBUS sockets |
| Matrix RGB Click (FT900) | Shield **socket 1** |
| WiFi ESP Click (ESP-WROOM-02, ESP-AT firmware) | Shield **socket 2** |
| 4 × 32x32 HUB75 panels + 5 V supply | Chained to the Matrix RGB Click in the 4S 64x64 pattern |

**Board switches:** set **SW4-3 ON** (Octo-SPI off) and **SW4-4 ON** (Arduino and mikroBUS on). The Arduino pins
share lines with the Octo-SPI flash, so the overlay also disables `ospi0`.

### Wiring

The shield does the wiring. This table only shows which pin is which (from the EK-RA8D2 user's manual, Table 20, and
Zephyr's `arduino_uno_click` shield):

| Signal | Socket | Arduino | RA8D2 | Use |
|---|---|---|---|---|
| SPI SCK / MISO / MOSI | 1+2 | D13 / D12 / D11 | P102 / P100 / P101 | SPI1 → FT900 |
| CS | 1 | D10 | P103 | Matrix RGB chip select (GPIO) |
| RST | 1 | A3 | P004 | Matrix RGB reset |
| PWM | 1 | D6 | P105 | Matrix RGB SLP (held high) |
| INT | 1 | D2 | P011 | Matrix RGB RDY |
| UART RX / TX | 1+2 | D0 / D1 | P808 / P809 | SCI7 (`uart7`) → ESP |
| RST | 2 | A2 | P003 | ESP reset |
| CS | 2 | D9 | P110 | ESP enable (CH_PD) |

All of it lives in [`firmware/boards/ek_ra8d2_r7ka8d2kflcac_cm85.overlay`](firmware/boards/ek_ra8d2_r7ka8d2kflcac_cm85.overlay).
Panel placement and rotation are set in [`firmware/include/app_config.h`](firmware/include/app_config.h). The
`/geometry` screen shows which panel is which, so you can check the placement.

### Why Wi-Fi and not BLE for the app

The app was going to use the BLE Click from the Renesas smartwatch. But the shield has only two sockets, and both are
already used (the board's own mikroBUS footprint uses the same pins). Wi-Fi was needed anyway for the clock, the
weather and Telegram. So the app talks to the frame through Firestore, and that also works when you are not at home.

## Build and flash

You need the [Zephyr SDK and west](https://docs.zephyrproject.org/latest/develop/getting_started/index.html). This
repo is a west manifest repo, pinned to Zephyr v4.5.0:

```sh
west init -l SoVa_DigiFrame        # run from the folder that contains this repo
west update
cp SoVa_DigiFrame/firmware/include/secrets.example.h SoVa_DigiFrame/firmware/include/secrets.h
# fill in secrets.h (see below)
west build -b ek_ra8d2/r7ka8d2kflcac/cm85 SoVa_DigiFrame/firmware
west flash                          # J-Link OB on the EK board
```

`secrets.h` is git-ignored, and the build stops if it is missing. It holds:

| Define | What |
|---|---|
| `WIFI_SSID`, `WIFI_PASSWORD` | Your Wi-Fi |
| `TELEGRAM_BOT_TOKEN`, `TELEGRAM_ALLOWED_CHAT_ID` | Bot from @BotFather; only this chat may send commands |
| `FIREBASE_PROJECT_ID`, `FIREBASE_API_KEY` | The SoVa app's Firebase project (Project settings → General) |
| `FIREBASE_FRAME_EMAIL`, `FIREBASE_FRAME_PASSWORD` | The frame's own Firebase account (see below) |

The serial console (the board's J-Link VCOM) shows the log: Wi-Fi join, time sync, weather and commands.

## Control

### SoVa app (Рамка tab)

The app writes `digiframe/control` in Firestore. The frame reads it every 2.5 s and applies the command when `seq`
changes. Every minute, and after each command, the frame writes `digiframe/status` (mode, message, brightness, last
applied `seq`, firmware version, and server time as `lastSeen`). The app uses that to show whether the frame is online.

One-time Firebase setup:

1. **Authentication** → add a third Email/Password user for the frame. Put its email and password in `secrets.h`.
2. In the app repo's `firestore.rules`, replace `DIGIFRAME@example.com` with that email, then publish the rules.
   Only the frame may write `status`. Only the two of you may write `control`, and the rules check its fields.
3. Copy the project ID and the Web API key into `secrets.h`. The API key only identifies the project; the rules do the
   access control.

The frame signs in through the Identity Toolkit REST API, keeps the ID token for 50 minutes, and signs in again on a
401/403.

### Telegram

`/clock` `/weather` `/air` `/birthday` `/sports` `/geometry` `/message TEXT` `/mode 0..6` `/brightness 0..100` `/help`

The bot is polled every 6 s. Messages from any other chat are ignored.

## How it works

- **Two threads.** The display thread (priority 7) renders and pushes frames to the FT900. The network thread
  (priority 5) does everything over ESP-AT: SNTP time every 10 min, app polling, the status report, Telegram,
  Open-Meteo weather and air quality, and the Wi-Fi check. A slow HTTPS request never stalls the display.
- **ESP-AT over UART** at 115200, with RX in an interrupt into an 8 KB ring buffer. TLS runs on the ESP. Requests
  longer than one `AT+CIPSEND` (the Firebase ID token header is about 1 KB) go out in chunks.
- **FT900 pacing.** Fast by default (1 MHz SPI, 1 ms gap between pixel commands). If the FT900 needs 3 recoveries
  before a whole frame gets through, the frame switches itself to safe pacing (100 kHz, 10 ms) and reports
  `safePacing` in its status.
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
| `CONFIG_DIGIFRAME_MATRIX_SPI_HZ` / `_PIXEL_GAP_US` | 1000000 / 1000 |
| `CONFIG_DIGIFRAME_SAFE_SPI_HZ` / `_SAFE_PIXEL_GAP_US` | 100000 / 10000 |
| `CONFIG_DIGIFRAME_AUTO_SAFE_PACING` | y |
| `CONFIG_DIGIFRAME_FRAME_MS` / `_FAST_FRAME_MS` | 500 / 120 |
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
  boards/      devicetree overlay for the EK-RA8D2 + shield
  include/     app_config.h (panels, brightness), secrets.example.h, headers
  src/         main.c (threads), digiframe64.c (screens), matrixrgb.c (FT900 driver),
               esp_uart.c / esp_at_net.c (Wi-Fi), remote_control.c (app), telegram_control.c,
               weather_data.c, clock.c, json_lite.c
tests/host/    PC tests and mocks
docs/previews/ rendered screens
west.yml       Zephyr v4.5.0 manifest
```

## Credits

The FT900 command layer is based on MikroE's Matrix RGB Click library (`Click.MatrixRgb`, MIT, see [NOTICE](NOTICE)). Weather and air quality
come from [Open-Meteo](https://open-meteo.com).
