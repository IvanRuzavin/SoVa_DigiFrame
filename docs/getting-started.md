# Getting started

From an empty PC to a running frame. For how it all works inside, see [architecture.md](architecture.md).

```mermaid
flowchart LR
    A["1. Hardware<br/>switches, shield, clicks"] --> B["2. Setup script<br/>tools, Zephyr, SDK"]
    B --> C["3. secrets.h<br/>Wi-Fi, Telegram, Firebase"]
    C --> D["4. Firebase<br/>frame account, rules"]
    D --> E["5. Build"]
    E --> F["6. Flash"]
    F --> G["7. Serial log"]
```

## 1. Hardware

1. On the EK-RA8D2 set **SW4-3 ON** (Octo-SPI flash off) and **SW4-4 ON** (Arduino and mikroBUS pins on).
2. Plug the **Click Shield for Arduino UNO (v101)** into the board's Arduino header and set both of its VIO switches to **3V3**.
3. **WiFi ESP Click** in shield **socket 1**, **Matrix RGB Click** in shield **socket 2**. Only socket 1 has its UART on D0/D1.
4. Chain the four 32x32 HUB75 panels to the Matrix RGB Click and give them their own 5 V supply.
5. Connect the board's debug USB port (the on-board J-Link) to the PC.

The WiFi ESP Click must run ESP-AT firmware at 115200 baud and join a 2.4 GHz network.

## 2. Install the tools

The repository has to sit inside a folder that becomes the **west workspace**: the scripts put `zephyr/`,
`modules/`, `.venv/` and `.west/` next to the repository. Use a folder of its own:

```
zephyr-ws/                  <- workspace (created by you)
├── SoVa_DigiFrame/         <- this repository
├── zephyr/                 <- Zephyr v4.5.0   (created by the script)
├── modules/                <- CMSIS, Renesas HAL
├── .venv/                  <- Python with west
└── build/                  <- your builds
```

```sh
mkdir zephyr-ws && cd zephyr-ws
git clone https://github.com/IvanRuzavin/SoVa_DigiFrame.git
```

### Windows

```powershell
powershell -ExecutionPolicy Bypass -File SoVa_DigiFrame\scripts\setup_windows.ps1
```

It installs Git, Python, CMake, Ninja, gperf, 7-Zip, Wget and SEGGER J-Link with `winget`, adds 7-Zip and J-Link to
your PATH, then sets up the workspace. Options: `-SkipTools` (you installed the tools yourself), `-Build` (build
the dual-core firmware at the end).

### Ubuntu

```sh
bash SoVa_DigiFrame/scripts/setup_ubuntu.sh
```

It installs Zephyr's apt packages and SEGGER J-Link (downloaded from segger.com, which accepts SEGGER's license),
sets up the workspace and adds you to the `dialout` group for the serial port. Options: `--no-jlink`, `--build`.

### What both scripts do

```mermaid
flowchart TB
    T["Host tools<br/>CMake, Ninja, gperf, Python, Git, J-Link"] --> V["Python venv in the workspace<br/>+ west"]
    V --> I["west init -l SoVa_DigiFrame<br/>west update (Zephyr v4.5.0, CMSIS, Renesas HAL)"]
    I --> R["pip install -r zephyr/scripts/requirements.txt<br/>west zephyr-export"]
    R --> S["west sdk install -t arm-zephyr-eabi<br/>(Zephyr SDK, ARM compiler only)"]
    S --> X["secrets.h from secrets.example.h<br/>(only if missing)"]
```

Both are safe to run again; each step is skipped when it is already done.

## 3. Credentials: `secrets.h`

The scripts create `firmware/include/secrets.h` from the example. It is git-ignored, and the build stops if it is
missing. Fill it in:

| Define | What |
|---|---|
| `WIFI_SSID`, `WIFI_PASSWORD` | your 2.4 GHz Wi-Fi |
| `TELEGRAM_BOT_TOKEN` | from @BotFather in Telegram |
| `TELEGRAM_ALLOWED_CHAT_ID` | chats that may send commands, comma separated (send any message to @userinfobot to get yours) |
| `FIREBASE_PROJECT_ID` | Firebase console → Project settings → General |
| `FIREBASE_API_KEY` | see below |
| `FIREBASE_FRAME_EMAIL`, `FIREBASE_FRAME_PASSWORD` | the frame's own Firebase account (step 4) |

Everything in this file ends up inside the firmware image, so keep built images private.

To start without Telegram or the app, leave the example values and add to `firmware/prj.conf`:

```
CONFIG_DIGIFRAME_TELEGRAM=n
CONFIG_DIGIFRAME_APP_CONTROL=n
```

**Where is the Web API key?** Newer Firebase consoles no longer show it under Project settings. Either download the
Android app's `google-services.json` (Project settings → General → Your apps) and copy `current_key`, or open
Google Cloud Console → APIs & Services → Credentials for the project. The key must have **no application
restriction** (an "Android apps" restriction blocks the frame's requests).

## 4. Firebase (only for the SoVa app)

1. **Authentication → Users → Add user**: an e-mail and password for the frame, e.g. `digiframe@your-domain`.
   Put them in `secrets.h`.
2. **Firestore Database → Rules**: in the published rules, add a function for the frame and the two `digiframe`
   blocks, then **Publish**:

   ```
   function isFrame() {
     return request.auth != null
       && request.auth.token.email == 'digiframe@your-domain';
   }

   match /digiframe/control {
     allow read: if isUs() || isFrame();
     allow write: if isUs()
       && request.resource.data.mode is int
       && request.resource.data.message is string
       && request.resource.data.message.size() <= 64
       && request.resource.data.brightness is int
       && (!('picture' in request.resource.data) || request.resource.data.picture is int);
   }
   match /digiframe/status {
     allow read: if isUs();
     allow write: if isFrame();
   }
   ```

   `isUs()` is the function the SoVa app's rules already have for your two accounts. Edit the published rules;
   do not paste the app repository's `firestore.rules` over them, it still has placeholder e-mails.

## 5. Build

Every new terminal, from the workspace folder:

| Windows | Ubuntu |
|---|---|
| `.\.venv\Scripts\Activate.ps1` | `source .venv/bin/activate` |

Then one of:

```sh
# Dual core: display on the Cortex-M85, network on the Cortex-M33
west build --sysbuild -d build -b ek_ra8d2/r7ka8d2kflcac/cm85 SoVa_DigiFrame/firmware

# Single core: everything on the Cortex-M85
west build -d build-single -b ek_ra8d2/r7ka8d2kflcac/cm85 SoVa_DigiFrame/firmware
```

Add `-p always` for a clean rebuild. Keep the two builds in separate folders (`-d`).

## 6. Flash

```sh
west flash -d build           # dual core: M33 image first, then the M85 image and a reset
west flash -d build-single    # single core
```

`west flash` uses the on-board J-Link (`JLink.exe` / `JLinkExe` must be on the PATH).

## 7. Serial log

The J-Link's virtual COM port carries the console at **115200 baud**:

- Windows: "JLink CDC UART Port (COMx)" in Device Manager; open it with PuTTY, Tera Term or the VS Code Serial
  Monitor.
- Ubuntu: `python -m serial.tools.miniterm /dev/ttyACM0 115200`

A healthy dual-core start looks like this (the single-core build has the same lines without `m85/` and `m33/`):

```
*** Booting Zephyr OS build v4.5.0 ***
<inf> m33/frame_link: Connected to the display core (Cortex-M85)
<inf> m33/net_core: SoVa DigiFrame network core on ek_ra8d2
*** Booting Zephyr OS build v4.5.0 ***
<inf> m85/digiframe: SoVa DigiFrame on ek_ra8d2: display here, network on the Cortex-M33
<inf> m85/matrixrgb: FT900 pacing: SPI 100000 Hz, up to 10000 us for RDY to drop
<inf> m85/frame_ipc: Cortex-M33 connected
<inf> m85/digiframe: Matrix RGB Click ready: 64x64, four panels
<inf> m33/network: ESP firmware: ...
<inf> m33/network: Joining Wi-Fi ...
<inf> m33/network: Wi-Fi connected
```

## Troubleshooting

| You see | Meaning and what to do |
|---|---|
| Nothing at all on the serial port | Wrong COM port, or another program holds it. Press the board's reset button after opening the port. |
| `R_SPI_B_Open error: 1`, thousands of times | SPI1 without interrupts: FSP refuses to open it. `prj.conf` must have `CONFIG_SPI_B_INTERRUPT=y` (it does since this was found). |
| `Matrix RGB Click did not answer (RDY timeout)` | The FT900 never raises RDY: Matrix RGB Click not in socket 2, SW4-4 off, or the panels' supply is off. |
| `ESP-AT did not answer: check SW4-4 and the WiFi ESP Click` | Not one byte came back from the ESP. Check: SW4-4 ON, the WiFi ESP Click in **socket 1** and fully seated (socket 2's UART is not on D0/D1), the shield's power, and that the click runs ESP-AT at 115200. The firmware's side (UART7 on P808/P809, RST P011 and EN P103 high) can be checked with a logic analyser on D0/D1. |
| Log says `Wi-Fi connected`, but the Wi-Fi dot (top-right pixel) stays red and the clock has no time | The M85 is not getting the M33's messages. Rebuild both images from this repo: the icmsg read buffer (`CONFIG_PBUF_RX_READ_BUF_SIZE=256`) must hold the largest message. |
| `Wi-Fi join failed` | Wrong SSID or password, or a 5 GHz-only network. |
| `Weather failed (HTTP ...)` / `Air quality failed` | The ESP has no internet, or its AT firmware lacks TLS (`AT+CIPSTART="SSL"`). |
| Firebase sign-in fails, `API_KEY_ANDROID_APP_BLOCKED` | The API key is restricted to the Android app; use the browser key or remove the restriction. |
| `Bad message from M33/M85 ... rebuild both images` | The two cores run images built from different versions of `frame_ipc.h`. Build with `--sysbuild` and flash both. |
| `Display core not connected: command dropped` | The M33 got a command before the IPC link was up; harmless right after boot. |
| No `m33/` lines at all in the dual build | The M33 was not started or crashed early: flash the dual build again with `west flash -d build` (both images). |
