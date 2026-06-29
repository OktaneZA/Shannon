# Shannon

> *My little desk oracle named Shannon.*

<!-- Device photo: save the picture of the running unit as docs/device.jpg -->
![Shannon showing live Claude usage on a LilyGo T-Display-S3](docs/device.jpg)

**Hardware:** LilyGo T-Display-S3 - buy at [lilygo.cc](https://lilygo.cc/products/t-display-s3) or [Alibaba](https://www.alibaba.com/product-detail/LILYGO-TTGO-T-Display-S3-with_1600761334050.html)

Shannon is an always-on desk display of your **Claude Pro/Max usage limits** on
a [LilyGo T-Display-S3](https://lilygo.cc/products/t-display-s3) (ESP32-S3, 1.9"
170×320 LCD). It mirrors your Claude Pro/Max usage limits:

- **Current session** (5-hour rolling) — % used + reset countdown
- **Weekly – all models** (7-day) — % used + reset day/time
- **Weekly – Sonnet** (and Opus if your account exposes it)

```
 Usage Monitor             MAX
 CURRENT SESSION            4%
 [##..............]
 Resets in 4h 47m
 WEEKLY - ALL MODELS        3%
 [#...............]
 Resets Thu 4:59 AM (2d 8h)
 WEEKLY - SONNET            2%
 [#...............]
 Resets Thu 4:59 AM (2d 8h)
 Updated 20:12:49   next: 3m
```

## How it gets the data

There is **no official public API** for Pro/Max session/weekly limits. The
device calls the same undocumented endpoint the Windows app
[`OktaneZA/ClaudeCodeUsage`](https://github.com/OktaneZA/ClaudeCodeUsage) uses:

```
GET https://api.anthropic.com/api/oauth/usage
Authorization: Bearer <oauth_access_token>
anthropic-beta: oauth-2025-04-20
accept: */*
User-Agent: claude-code/<version>
```

Response: `five_hour`, `seven_day`, `seven_day_sonnet` (+ optional
`seven_day_opus`), each `{ utilization, resets_at }`.

> ⚠️ This is reverse-engineered and may change or break without notice.

## Requirements (on your PC)

- **Hardware:** a LilyGo T-Display-S3 and a USB-C **data** cable (charge-only
  cables won't enumerate a COM port).
- **OS:** Windows 10/11. The installer is PowerShell 5.1+ (built in). For
  macOS/Linux see [Other platforms](#other-platforms) below.
- **PlatformIO Core** (builds & flashes the firmware) — either:
  - the **PlatformIO IDE** extension in VS Code (easiest); the installer
    auto-finds `pio` at `%USERPROFILE%\.platformio\penv\Scripts\pio.exe`, or
  - the standalone CLI: `pip install -U platformio` (needs Python 3), or the
    official [`get-platformio.py`](https://docs.platformio.org/en/latest/core/installation/methods/installer-script.html)
    script.
  - Not needed if you only ever run with `-SkipFlash` / `-Refresh` on an
    already-flashed board.
- **Internet** for the **first** build — it downloads the ESP32 toolchain and
  libraries (~hundreds of MB, one-time; cached afterwards).
- **Claude Pro or Max** subscription with a Claude login on this machine (so
  `~/.claude/.credentials.json` exists) — or run `claude setup-token` to mint a
  token you paste in.
- **USB driver:** none needed on Windows 11 — the board enumerates as a COM port
  via the built-in driver (no CP210x/CH340 driver required; this board uses the
  ESP32-S3 native USB).

## Install (Windows)

PowerShell blocks unsigned scripts under its default policy, so launch it with
`-ExecutionPolicy Bypass` (this affects only that one invocation):

```powershell
cd c:\Projects\TokenDevice
powershell -ExecutionPolicy Bypass -File .\installer\install.ps1
```

The installer will:

1. Read your OAuth token from `~/.claude/.credentials.json` (or prompt you to
   paste one from `claude setup-token`).
2. **Validate** it against the usage endpoint and print your current numbers.
3. Ask for your WiFi SSID / password (2.4 GHz) and optional timezone.
4. Build & flash the firmware (`pio run -t upload`).
5. Push WiFi + token to the board over USB into NVS.

The token is sent only over the local USB serial link and stored in the
device's NVS — it is never written to the firmware binary or to git.

### Refresh the token later (no reflash)

```powershell
./installer/install.ps1 -Refresh
```

Token-only update: it auto-detects the port, re-reads your token, and pushes
just the token to the board (keeping the stored WiFi/timezone). The board has a
short listen-window at boot, so it picks up the new token and restarts.

(`-SkipFlash` without `-Refresh` re-provisions WiFi **and** token, re-prompting
for the WiFi password.)

### Timezone

Pass a POSIX TZ string so reset times show in local time, e.g.:

```powershell
./installer/install.ps1 -Tz "AEST-10AEDT,M10.1.0,M4.1.0/3"
```

Default is UTC.

## Buttons

- **Top (GPIO14):** force an immediate refresh.
- **Bottom / BOOT (GPIO0):** short press = dim/brighten; long press (>2 s) =
  re-enter provisioning; **hold at power-up** = re-provision.

## Token lifecycle & security notes

- The Claude access token expires ~hourly and its refresh token **rotates**.
  Using the device with that shared token would fight your existing login, so
  prefer a **dedicated** token from `claude setup-token` (≈1-year). If the
  device shows "Re-auth needed", re-run the installer with `-Refresh`.
- The token lives in the device's flash (NVS). Anyone with physical access
  could read it — fine for a personal desk device; don't deploy it somewhere
  untrusted.

## Project layout

```
platformio.ini
installer/install.ps1        # read creds → validate → flash → provision
src/
  main.cpp                   # boot → provision-or-run, poll loop, buttons
  Config.h                   # endpoint, headers, intervals, pins, thresholds
  LGFX_TDisplayS3.h          # LovyanGFX panel config for the T-Display-S3
  UsageData.h                # parsed model
  UsageClient.{h,cpp}        # HTTPS GET + JSON parse, 401/429 handling
  TimeUtil.{h,cpp}           # SNTP, ISO-8601 parse, countdowns
  Provisioning.{h,cpp}       # NVS + serial config handshake
  Display.{h,cpp}            # LovyanGFX widget rendering
```

## Other platforms

The installer is Windows-only (PowerShell). On macOS/Linux:

1. Build & flash with PlatformIO: `pio run -t upload`.
2. Provision over serial using the Manual provisioning JSON line below (send it
   to the board's serial port at 115200 baud, e.g. with `pio device monitor` or
   a short script).

Your OAuth token lives in `~/.claude/.credentials.json` (Linux) or the login
keychain item `Claude Code-credentials` (macOS); `claude setup-token` also works
on any platform.

## Manual provisioning (no installer)

After flashing, send one JSON line at 115200 baud:

```json
{"ssid":"MyWiFi","pass":"secret","token":"sk-ant-oat01-...","tz":"UTC0"}
```

The board replies `PROVISION_OK` and restarts.
