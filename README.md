# Shannon

> *My little desk oracle named Shannon.*

![Shannon showing live Claude usage on a LilyGo T-Display-S3](docs/ShannonESP32.jpg)

**Hardware:** LilyGo T-Display-S3 - buy at [lilygo.cc](https://lilygo.cc/products/t-display-s3) or [Alibaba](https://www.alibaba.com/product-detail/LILYGO-TTGO-T-Display-S3-with_1600761334050.html)

Shannon is an always-on desk display of your **Claude Pro/Max usage limits** on
a [LilyGo T-Display-S3](https://lilygo.cc/products/t-display-s3) (ESP32-S3, 1.9"
170×320 LCD). It shows whichever providers are logged in on your PC and, when
both are present, auto-cycles between them every 20 seconds; each page is
labelled with the provider and plan.

- **Claude** (Pro/Max): current session (5-hour) + weekly (all models) + weekly Sonnet
- **Codex** (ChatGPT Plus/Pro): current session (5-hour) + weekly

```
 Claude                    MAX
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

When Codex is also configured, a second page (header **Codex / PLUS**, a 5-hour
row and a weekly row) cycles in every 20 seconds.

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

For **Codex**, Shannon calls the endpoint the Codex CLI itself polls (from the
`openai/codex` source):

```
GET https://chatgpt.com/backend-api/wham/usage
Authorization: Bearer <access_token>     # from ~/.codex/auth.json
ChatGPT-Account-Id: <account_id>
User-Agent: codex-cli/<version>
```

Response: `plan_type` plus `rate_limit.primary_window` (5-hour) and
`secondary_window` (weekly), each `{ used_percent, reset_at }`. Same caveat — both
endpoints are reverse-engineered and may change without notice.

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
- **ChatGPT Plus/Pro with Codex** (optional) — the Codex CLI logged in so
  `~/.codex/auth.json` exists. Adds a second, auto-cycling provider page.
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

1. Discover whichever providers are logged in — Claude
   (`~/.claude/.credentials.json`) and/or Codex (`~/.codex/auth.json`).
2. **Validate** each token against its usage endpoint and print your numbers.
3. Ask for your WiFi SSID / password (2.4 GHz) and optional timezone.
4. Build & flash the firmware (`pio run -t upload`).
5. Push WiFi + token(s) to the board over USB into NVS.

Flags: `-NoCodex` / `-NoClaude` to scope to one provider; `-CodexHome <path>` to
read a dedicated Codex login (a separate `codex login` so on-device use never
rotates your main CLI's token).

Tokens are sent only over the local USB serial link and stored in the device's
NVS — never written to the firmware binary or to git.

### Refresh the token later (no reflash)

```powershell
./installer/install.ps1 -Refresh
```

Token-only update for **both** providers: it auto-detects the port, re-reads the
Claude and Codex tokens, and pushes just the tokens to the board (keeping the
stored WiFi/timezone). The board has a short listen-window at boot, so it picks
up the new tokens and restarts.

(`-SkipFlash` without `-Refresh` re-provisions WiFi **and** token, re-prompting
for the WiFi password.)

### Timezone

Pass a POSIX TZ string so reset times show in local time, e.g.:

```powershell
./installer/install.ps1 -Tz "AEST-10AEDT,M10.1.0,M4.1.0/3"
```

Default is UTC.

## Buttons

- **Top (GPIO14):** flip to the next provider (when both are configured) and
  force an immediate refresh.
- **Bottom / BOOT (GPIO0):** short press = dim/brighten; long press (>2 s) =
  re-enter provisioning; **hold at power-up** = re-provision.

## Token lifecycle & security notes

- The Claude CLI login token in `~/.claude/.credentials.json` expires in **~8
  hours**, and its refresh token **rotates**. The installer sends only the
  *access* token — the refresh token never reaches the board — so the device
  holds a static copy it cannot renew, and shows **RE-AUTH** once it lapses.
  Running the device off a plain USB charger makes this obvious: with no PC to
  re-run the installer, Claude dies within a day while Codex (~10-day token)
  keeps working.
- **`claude setup-token` does NOT work for this device.** Its ≈1-year token is
  scoped for inference (`CLAUDE_CODE_OAUTH_TOKEN`); the usage endpoint rejects
  it with **403 Forbidden**, so the device shows a permanent RE-AUTH. Verified
  2026-07-20 — the installer's validation step fails before the board is even
  reached. Only the short-lived CLI login token is accepted.
- There is therefore **no long-lived Claude option today**. The practical
  choices are to re-run `-Refresh` when it lapses, or to teach the firmware the
  OAuth refresh flow using a **dedicated** Claude login (a separate
  `CLAUDE_CONFIG_DIR`, mirroring what `-CodexHome` does for Codex) so the
  rotating refresh token never fights your main CLI session.
- The Codex token (`~/.codex/auth.json`) is a JWT lasting **~10 days**, so it
  needs re-provisioning roughly weekly unless you use `-CodexHome`.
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

## Tests

Run the host-side time and retry-policy tests on a machine with a native C++
compiler:

```powershell
pio test -e native
```

Compile the Arduino-side parser, countdown, and provisioning tests without a
connected board:

```powershell
pio test -e lilygo-t-display-s3 --without-uploading --without-testing
```

To execute those tests on hardware, connect the board and omit both `--without`
flags. CI runs the host tests, firmware build, embedded test compilation, and a
PowerShell parser check for the installer.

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
