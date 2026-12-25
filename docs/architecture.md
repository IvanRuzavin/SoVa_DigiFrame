# How SoVa DigiFrame works

This page explains the whole system with diagrams: the hardware, the two firmware builds, how the two cores of the
RA8D2 share the work, how a frame gets onto the LEDs, and how Telegram and the SoVa app reach the frame. For setup
and flashing, see [getting-started.md](getting-started.md).

- [1. The hardware](#1-the-hardware)
- [2. Two builds: single core and dual core](#2-two-builds-single-core-and-dual-core)
- [3. Inside the firmware](#3-inside-the-firmware)
- [4. The two cores talking: IPC](#4-the-two-cores-talking-ipc)
- [5. Boot](#5-boot)
- [6. From pixels to LEDs](#6-from-pixels-to-leds)
- [7. The network thread](#7-the-network-thread)
- [8. Telegram and the SoVa app](#8-telegram-and-the-sova-app)
- [9. Time and brightness](#9-time-and-brightness)
- [10. The build system](#10-the-build-system)
- [11. Source map](#11-source-map)

## 1. The hardware

```mermaid
flowchart LR
    PC["PC<br/>west flash, serial log"]
    subgraph EK["Renesas EK-RA8D2"]
        JL["On-board J-Link OB<br/>SWD + virtual COM port"]
        subgraph MCU["RA8D2 MCU"]
            M85["Cortex-M85<br/>1 GHz"]
            M33["Cortex-M33<br/>250 MHz"]
        end
        ARD["Arduino UNO header"]
    end
    subgraph SH["Click Shield for Arduino UNO v101"]
        S1["mikroBUS socket 1"]
        S2["mikroBUS socket 2"]
    end
    MRGB["Matrix RGB Click<br/>FT900 HUB75 controller"]
    ESP["WiFi ESP Click<br/>ESP-WROOM-02, ESP-AT"]
    PANELS["4 x 32x32 HUB75 panels<br/>= one 64x64 picture"]
    NET(("Internet"))

    PC -- USB --> JL
    JL -- "SWD (flash, debug)" --> MCU
    JL -- "UART8 (console)" --- M85
    MCU --- ARD --- SH
    S1 -- "UART7 + RST/EN" --- ESP
    S2 -- "SPI1 + CS/RST/SLP/RDY" --- MRGB
    MRGB -- "HUB75 ribbon chain" --> PANELS
    ESP -. "2.4 GHz Wi-Fi" .- NET
```

| Signal | Shield socket | Arduino pin | RA8D2 pin | Used for |
|---|---|---|---|---|
| UART RX / TX | 1 | D0 / D1 | P808 / P809 | UART7 to the ESP |
| RST | 1 | D2 | P011 | ESP reset |
| CS | 1 | D10 | P103 | ESP enable (CH_PD) |
| SPI SCK / MISO / MOSI | 1+2 | D13 / D12 / D11 | P102 / P100 / P101 | SPI1 to the FT900 |
| CS | 2 | D8 | PD01 | FT900 chip select (driven as a GPIO) |
| RST | 2 | D3 | P811 | FT900 reset |
| PWM | 2 | D9 | P110 | FT900 SLP, held high |
| INT | 2 | A2 | P003 | FT900 RDY ("ready for the next command") |

Only socket 1 of the v101 shield has its UART on D0/D1 (SCI7); socket 2's UART is on D4/D5. That is why the ESP
sits in socket 1. The shield's level shifters need both VIO switches on 3V3.

Board switches: **SW4-3 ON** (turns the Octo-SPI flash off, it shares the Arduino pins) and **SW4-4 ON** (turns the
Arduino and mikroBUS pins on).

The four panels are placed and rotated in software: `DF64_TOP_LEFT_PANEL`, `DF64_P1_ROTATION`,
`DF64_P1_FT900_SLOT` and the rest in [`app_config.h`](../firmware/include/app_config.h). The `/geometry` screen
draws each panel's number so you can check the placement.

## 2. Two builds: single core and dual core

The same source tree builds two ways. The network code is identical in both; only the way its results reach the
display changes.

```mermaid
flowchart TB
    subgraph SINGLE["west build: single core"]
        direction LR
        subgraph S85["Cortex-M85"]
            SD["display thread<br/>priority 7"]
            SN["network thread<br/>priority 5"]
            SN -- "frame_link_local.c<br/>(function calls)" --> SD
        end
        S33["Cortex-M33<br/>not started"]
    end
    subgraph DUAL["west build --sysbuild: dual core"]
        direction LR
        subgraph D85["Cortex-M85"]
            DD["display thread"]
        end
        subgraph D33["Cortex-M33"]
            DN["network thread"]
        end
        DN -- "frame_link_ipc.c to frame_ipc_display.c<br/>(IPC messages over shared memory)" --> DD
    end
```

| | Single core | Dual core |
|---|---|---|
| Command | `west build -b ek_ra8d2/r7ka8d2kflcac/cm85 firmware` | the same with `--sysbuild` |
| Images | 1 (M85) | 2 (`firmware` on the M85, `net_core` on the M33) |
| Network results | function calls on one core | IPC messages between the cores |
| A stuck HTTPS request | the display still runs (threads) | the display still runs (separate core) |
| A crash in the network code | stops the whole frame | stops only the M33; the clock keeps running |
| Logs | one console | one console; lines start with `m85/` or `m33/` |

Both threads spend most of their time waiting (for the ESP's UART replies and for the FT900's RDY line), so the
dual-core build is not faster. What it gives is isolation, and a working example of AMP (asymmetric
multiprocessing) on the RA8.

## 3. Inside the firmware

Dual-core build. Arrows show who calls whom, or which way the data goes.

```mermaid
flowchart LR
    subgraph M33["Cortex-M33: net_core image"]
        NT["network.c<br/>network thread"]
        TG["telegram_control.c"]
        RC["remote_control.c<br/>Firestore"]
        WD["weather_data.c<br/>Open-Meteo JSON"]
        AT["esp_at_net.c<br/>AT commands, HTTPS"]
        EU["esp_uart.c<br/>UART7 IRQ, 8 KB ring"]
        FL["frame_link_ipc.c<br/>frame_link_*() and df64_*() stand-ins"]
        LB["log backend<br/>(Zephyr multi-domain)"]
        NT --> TG & RC & WD
        NT --> AT --> EU
        TG & RC --> AT
        NT -- "time, weather, Wi-Fi" --> FL
        TG & RC -- "df64_set_mode()<br/>df64_set_message()<br/>df64_set_brightness_percent()" --> FL
    end

    subgraph SHM["Shared SRAM (end of sram1)"]
        IPC0[("ipc0<br/>2 x 4 KB<br/>mailbox 0")]
        IPC1[("ipc1<br/>2 x 4 KB<br/>mailbox 1")]
    end

    subgraph M85["Cortex-M85: firmware image"]
        FI["frame_ipc_display.c"]
        FS["frame_state.c<br/>weather, air, Wi-Fi"]
        CK["clock.c<br/>UTC + Belgrade time"]
        DT["main.c<br/>display thread"]
        DF["digiframe64.c<br/>screens, 64x64 canvas"]
        MX["matrixrgb.c<br/>FT900 driver, SPI1"]
        LL["log link"]
        CON["UART8 console<br/>J-Link COM port"]
        FI --> FS & CK
        FI -- "mode, message, brightness" --> DF
        DT --> FS & CK
        DT --> DF --> MX
        LL --> CON
    end

    FL <--> IPC0 <--> FI
    LB --> IPC1 --> LL
```

The single-core build has the same boxes without the IPC layer: `network.c` calls `frame_link_local.c`, which
writes straight into `frame_state.c` and `clock.c`, and the Telegram/app code calls the real `df64_*()` functions
in `digiframe64.c`.

## 4. The two cores talking: IPC

### Shared memory and mailboxes

Zephyr's IPC service with the `icmsg` backend moves messages through ring buffers in shared SRAM. A message is
copied into the buffer, then the RA8D2's IPC mailbox raises an interrupt on the other core.

| Address | Size | Instance | Direction | Carries |
|---|---|---|---|---|
| `0x22100000` | 624 KB | | | the M33's own RAM (`sram1`, shortened) |
| `0x2219c000` | 4 KB | ipc0 | M85 to M33 | screen state |
| `0x2219d000` | 4 KB | ipc0 | M33 to M85 | network results, screen commands |
| `0x2219e000` | 4 KB | ipc1 | M85 to M33 | log link control |
| `0x2219f000` | 4 KB | ipc1 | M33 to M85 | the M33's log messages |

Both images include [`firmware/boards/ek_ra8d2_ipc.dtsi`](../firmware/boards/ek_ra8d2_ipc.dtsi), so they cannot
disagree on these addresses. The M85 runs without data cache, so the buffers need no cache maintenance.

icmsg reads each message into a buffer of `CONFIG_PBUF_RX_READ_BUF_SIZE` bytes. A bigger message is never read and
the link stalls on it for good: no error, just nothing more arrives. The default (128) is smaller than the weather
message (136 bytes) and the screen state, so both images set it to 256, and `frame_ipc.h` refuses to build if a message outgrows it.

Peripherals are split the same way, in the two devicetree overlays: the M85 keeps SPI1, the Matrix RGB pins and the
UART8 console; the M33 gets UART7 and the ESP pins. Each side disables what belongs to the other.

### Messages

Defined in [`frame_ipc.h`](../firmware/include/frame_ipc.h). Every message starts with a type, a protocol version
and a sequence number.

| Message | Direction | Body | When |
|---|---|---|---|
| `WIFI` | M33 to M85 | joined yes/no | Wi-Fi joins or drops |
| `UTC` | M33 to M85 | Unix seconds | after each SNTP sync (every 10 min) |
| `WEATHER` | M33 to M85 | `weather_data_t` | every 20 min |
| `AIR` | M33 to M85 | `air_data_t` | every 30 min |
| `SET_MODE` | M33 to M85 | screen 0..6 | Telegram or app command |
| `SET_MESSAGE` | M33 to M85 | up to 64 characters, UTF-8 (128 bytes) | Telegram or app command |
| `SET_BRIGHTNESS` | M33 to M85 | 0..100 % | Telegram or app command |
| `SET_PICTURE` | M33 to M85 | picture 0..4 | Telegram or app command |
| `STATE` | M85 to M33 | acknowledged seq, mode, picture, brightness %, FT900 level, safe pacing, message | after each command, and every second |

### A command, step by step

The Telegram and app code was written for one core: it calls `df64_set_mode()` and then reads `df64_get_*()` for
its reply. On the M33 those functions are stand-ins that send a command and wait until the M85 has applied it, so
the reply shows the real state, including the brightness level the M85 computes from its schedule.

```mermaid
sequenceDiagram
    participant TG as telegram_control.c (M33)
    participant FL as frame_link_ipc.c (M33)
    participant FI as frame_ipc_display.c (M85)
    participant DF as digiframe64.c (M85)

    TG->>FL: df64_set_brightness_percent(40)
    FL->>FI: SET_BRIGHTNESS 40, seq 7
    Note over FL: waits up to 200 ms for seq 7
    FI->>DF: df64_set_brightness_percent(40)
    FI->>FL: STATE ack 7, 40 %, level 2
    FL-->>TG: returns
    TG->>FL: df64_get_brightness_level()
    FL-->>TG: 2 (from the last STATE)
    Note over TG: replies "Brightness 40% (FT900 2)"
```

If the link drops and comes back, the M33 sends its last Wi-Fi state, weather, air quality and the current time
again, so the display never keeps stale data.

## 5. Boot

```mermaid
sequenceDiagram
    participant M85 as Cortex-M85
    participant M33 as Cortex-M33
    participant ESP as WiFi ESP Click

    Note over M85: reset, clocks, drivers (SPI1, UART8, mailboxes)
    M85->>M33: R_BSP_SecondaryCoreStart() in soc_late_init_hook
    Note over M85: display thread starts, main() opens ipc0
    Note over M33: drivers (UART7, GPIO, mailboxes), SYS_INIT opens ipc0
    M33-->>M85: ipc0 bound (both sides ready)
    M85->>M33: STATE (current mode, brightness)
    M33->>M85: WIFI, WEATHER, AIR (placeholders until fetched)
    Note over M85: FT900 reset and setup, "Matrix RGB Click ready"
    Note over M33: network thread starts
    M33->>ESP: reset pulse, then AT, ATE0, AT+CWJAP
    ESP-->>M33: OK, Wi-Fi connected
    M33->>M85: WIFI joined
    M33->>ESP: AT+CIPSNTPTIME?
    M33->>M85: UTC
    Note over M85: the clock shows real time
```

The M33's image sits at `0x020C0000` in the MRAM (code memory), the M85's at `0x02000000`. `west flash` writes the
M33's image first, then the M85's, and resets the M85, which starts the M33 again with its new image.

## 6. From pixels to LEDs

The display thread draws a whole 64x64 picture into memory, then sends only the pixels that changed. The FT900
takes one pixel per SPI command and needs about 2 ms for each (up to 2.3 ms measured), plus 0.4 ms for the 5 bytes at
100 kHz: a few hundred pixels a second. A whole picture takes seconds, but between frames only a few pixels change.

The SPI clock stays at 100 kHz. At 1 MHz the FT900 behind the Click Shield v101 (TXS0108 level shifters) took every
command and answered RDY, but what it received was garbled and the panels stayed dark.

The handshake matters. RDY is high while the FT900 can take a command. After a command it drops RDY only when it
gets to it, which can take over 2 ms. So the driver waits for RDY to **drop** after each command, then for it to
**rise** before the next. A fixed pause (the old 1 ms) sometimes sent the next command while RDY was still high
from before; the busy FT900 then lost bytes and stalled.

```mermaid
flowchart TB
    A["When the last frame is out, at most every 40 ms<br/>(120 ms on the birthday screen)"] --> B["frame_state_get()<br/>clock_local()"]
    B --> C["df64_render()<br/>draw the screen into desired[64x64] (RGB565)<br/>and update the brightness schedule"]
    C --> D{"df64_service()<br/>next pixel: desired != shown?"}
    D -- "same" --> D
    D -- "changed" --> E["controller_xy()<br/>logical x,y to panel position,<br/>rotation and FT900 slot"]
    E --> F["wait for RDY high<br/>(500 ms timeout)"]
    F -- ready --> G["one 5-byte SPI command<br/>CS low, cmd + x + y + color, CS high"]
    G --> H["wait for RDY to drop (FT900 took it),<br/>at most 10 ms<br/>shown[x,y] = desired[x,y]"]
    H --> D
    F -- timeout --> R["FT900 offline:<br/>reset it and resend the whole picture.<br/>After 3 failures, switch to safe pacing<br/>(100 kHz, 10 ms) for good"]
    R --> D
```

At most 64 pixels go out per `df64_service()` call, so the thread can check for a new frame or a brightness change
in between. Brightness is a single FT900 command for all four panels.

The clock scene's animation loops all the time: the two owls look around and blink together, stars twinkle one after another,
rain and snow fall, the sun's rays turn. It follows the time since boot (`anim_ms` in `df64_time_t`), not the number
of frames, so it keeps its speed; if the FT900 falls behind, a step is skipped rather than slowed down. The periods
are in [`app_config.h`](../firmware/include/app_config.h) (`DF64_OWL_LOOK_MS`, `DF64_STAR_STEP_MS`,
`DF64_RAIN_STEP_MS` and so on). With them the frame runs at about 23 frames a second and the loops use about 100 pixels
a second on a clear night (up to about 270 in rain), within what the FT900 can take.

From 22:00 to 07:00 the owls sleep: they lie on the branch in nightcaps and three z's rise above each, one per
`DF64_ZZZ_STEP_MS`. Below 5 °C (`DF64_SCARF_BELOW_X10`) they wear scarves, each in its own colours.

The screens: `0` clock (time, a scene with two owls with the real sun and moon position, weather footer), `1` weather,
`2` air quality, `3` message (word-wrapped over the whole frame, as big as it fits, static), `4` birthday,
`5` picture (`0` heart, `1` owls, `2` flowers, `3` rainbow, `4` stars, chosen with the `picture` field or
`/picture`), `6` panel geometry test. Rendered previews
are in [`docs/previews`](previews).

## 7. The network thread

One thread does all network work, one request at a time, because the ESP has one TLS socket. All HTTPS goes
through the ESP's own TLS (`AT+CIPSTART="SSL"`); requests longer than 2 KB are sent in several `AT+CIPSEND`s.

```mermaid
flowchart TB
    S(["start: UART7 RX interrupt on,<br/>ESP reset pulse"]) --> J{"Wi-Fi joined?"}
    J -- no --> W["AT, ATE0, AT+CWMODE=1,<br/>AT+CWJAP=ssid,password"]
    W -- failed --> P["wait 5 s"] --> J
    W -- ok --> J
    J -- yes --> T["SNTP time<br/>every 10 min"]
    T --> APP["SoVa app: read digiframe/control<br/>every 2.5 s"]
    APP --> ST["SoVa app: write digiframe/status<br/>every 60 s, and right after a command"]
    ST --> TGP["Telegram: getUpdates<br/>every 6 s"]
    TGP --> WX["Open-Meteo weather every 20 min,<br/>air quality every 30 min"]
    WX --> C["Wi-Fi check every 60 s"]
    C -- "lost" --> J
    C -- ok --> Z["sleep 50 ms"] --> J
```

The order matters: app commands come first because a person is waiting for them.

## 8. Telegram and the SoVa app

```mermaid
flowchart LR
    U1["You, in Telegram"] -- "/message HI" --> TGAPI["api.telegram.org"]
    U2["SoVa app, Рамка tab"] -- "writes digiframe/control<br/>{mode, message, brightness, seq}" --> FS[("Cloud Firestore")]
    TGAPI -- "getUpdates (polled)" --> ESP["ESP-AT HTTPS"]
    FS -- "GET digiframe/control (polled)" --> ESP
    ESP --> M33["network thread"]
    M33 -- "sendMessage (reply)" --> TGAPI
    M33 -- "commit digiframe/status<br/>{mode, message, ackSeq, lastSeen, ...}" --> FS
    FS -- "status shows online/offline" --> U2
    M33 -- "screen commands" --> M85["display"]
```

**Telegram.** The frame polls `getUpdates` and takes one update at a time. Only chat IDs listed in
`TELEGRAM_ALLOWED_CHAT_ID` are obeyed; other chats are skipped. Commands: `/clock` `/weather` `/air` `/birthday`
`/picture [heart|owls|flowers|rainbow|stars]` `/heart` `/geometry` `/message TEXT` `/mode 0..6`
`/brightness 0..100|auto` `/help`.

**The SoVa app.** The app writes `digiframe/control`. The frame signs in with its own Firebase account (the
Identity Toolkit REST API), keeps the ID token for 50 minutes, reads the document, and applies it when `seq`
changes. It then writes `digiframe/status`, which the app uses to show whether the frame is online. The Firestore
rules let only the frame's account write the status, and only the couple's accounts write the control document.

```mermaid
sequenceDiagram
    participant App as SoVa app
    participant FS as Firestore
    participant M33 as Frame, network
    participant M85 as Frame, display

    M33->>FS: sign in (frame e-mail and password)
    FS-->>M33: ID token, valid 60 min
    App->>FS: digiframe/control seq 12, mode 3, message "HI"
    loop every 2.5 s
        M33->>FS: GET digiframe/control (token)
    end
    FS-->>M33: seq 12 (new)
    M33->>M85: SET_MESSAGE "HI", SET_MODE 3
    M85-->>M33: STATE ack
    M33->>FS: POST :commit digiframe/status ackSeq 12, lastSeen = server time
    FS-->>App: status update (ackSeq 12 = command applied)
```

## 9. Time and brightness

**Time.** The ESP gets UTC by SNTP (`pool.ntp.org`, `time.google.com`). The firmware stores "UTC at uptime T" and
adds the time since then from the kernel's uptime counter, so the clock does not drift between syncs. Belgrade
time with EU summer time rules is computed in [`clock.c`](../firmware/src/clock.c); host tests cover the switch days.

**Brightness.** The FT900 has one 0..255 brightness for all panels. The LEDs are very bright, so the levels are low.

```mermaid
stateDiagram-v2
    [*] --> Day: power on (also before the time is known)
    Day --> Night: at 21.00
    Night --> Day: at 07.00
    Day: Day, FT900 level 4
    Night: Night, FT900 level 1
    Day --> DayManual: brightness from Telegram or the app
    DayManual --> Night: at 21.00, manual value dropped
    Night --> NightManual: brightness from Telegram or the app
    NightManual --> Day: at 07.00, manual value dropped
    DayManual: Day, level 4 x percent
    NightManual: Night, level 1 x percent
```

The levels and switch times are `DF64_DAY_BRIGHTNESS`, `DF64_NIGHT_BRIGHTNESS`, `DF64_DAY_START_MIN` and
`DF64_NIGHT_START_MIN` in [`app_config.h`](../firmware/include/app_config.h).

## 10. The build system

The repository is a west manifest: `west update` fetches Zephyr v4.5.0 and only the modules this board needs
(CMSIS and the Renesas HAL).

```mermaid
flowchart TB
    CMD["west build --sysbuild -b ek_ra8d2/r7ka8d2kflcac/cm85 firmware"] --> SB["sysbuild<br/>reads firmware/sysbuild.cmake"]
    SB --> I1["image 'firmware'<br/>board ek_ra8d2/.../cm85"]
    SB --> I2["image 'net_core'<br/>board ek_ra8d2/.../cm33"]
    I1 --> K1["prj.conf<br/>+ sysbuild/firmware.conf<br/>(DIGIFRAME_DUAL_CORE, start the M33, IPC, log link)"]
    I1 --> D1["sysbuild/firmware.overlay<br/>= boards/..._cm85.overlay<br/>+ boards/ek_ra8d2_ipc.dtsi<br/>- UART7"]
    I2 --> K2["net_core/prj.conf<br/>(IPC, log backend, no console)"]
    I2 --> D2["net_core/boards/..._cm33.overlay<br/>+ boards/ek_ra8d2_ipc.dtsi<br/>UART7 and ESP pins only"]
    K1 & D1 --> H1["build/firmware/zephyr/zephyr.hex"]
    K2 & D2 --> H2["build/net_core/zephyr/zephyr.hex"]
    H2 --> F["west flash: net_core first,<br/>then firmware + reset"]
    H1 --> F
```

Without `--sysbuild`, only `prj.conf` and `boards/ek_ra8d2_r7ka8d2kflcac_cm85.overlay` are used, and
`CMakeLists.txt` adds the network sources to the M85 image.

**Tests.** `tests/host/run.sh` compiles the real rendering, panel mapping, clock, JSON, Telegram and app-protocol
code for the PC with the FT900 and the RTOS mocked. CI ([`.github/workflows/build.yml`](../.github/workflows/build.yml))
runs them and builds both firmware variants.

## 11. Source map

| File | Core (dual build) | What it does |
|---|---|---|
| `firmware/src/main.c` | M85 | display thread; in the dual build also opens the IPC link |
| `firmware/src/digiframe64.c` | M85 | screens, 64x64 canvas, dirty-pixel sending, brightness schedule |
| `firmware/src/matrixrgb.c` | M85 | FT900 commands over SPI1, RDY handshake, pacing |
| `firmware/src/frame_state.c` | M85 | latest weather, air quality and Wi-Fi state for the display |
| `firmware/src/frame_ipc_display.c` | M85 | dual build: receives from the M33, sends the screen state |
| `firmware/src/clock.c` | both | SNTP parsing, UTC plus uptime, Belgrade time |
| `firmware/src/weather_data.c` | both | Open-Meteo JSON parsing (M33), texts and tips for the screens (M85) |
| `firmware/src/network.c` | M33 (M85 in the single build) | the network thread |
| `firmware/src/frame_link_local.c` | M85, single build only | network results straight to `frame_state.c` |
| `firmware/net_core/src/frame_link_ipc.c` | M33 | network results and screen commands over IPC |
| `firmware/src/esp_uart.c` | M33 | UART7 with an RX interrupt into an 8 KB ring buffer, ESP reset |
| `firmware/src/esp_at_net.c` | M33 | AT commands, HTTPS requests and responses |
| `firmware/src/telegram_control.c` | M33 | Telegram polling, chat filter, commands, replies |
| `firmware/src/remote_control.c` | M33 | Firebase sign-in, Firestore control and status |
| `firmware/src/json_lite.c` | both | small JSON helpers |
| `firmware/src/utf8_text.c` | both | UTF-8 decoding, reducing a message to the letters the font has |
| `firmware/include/frame_ipc.h` | both | the IPC message format |
| `firmware/include/app_config.h` | M85 | panel placement, brightness levels and times |
| `firmware/include/secrets.h` | M33 | Wi-Fi, Telegram, Firebase credentials (git-ignored) |
