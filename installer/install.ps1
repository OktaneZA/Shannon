#requires -Version 5.1
<#
.SYNOPSIS
  Installer for Shannon, the ESP32 Claude usage monitor.

  Steps:
    1. Obtain an OAuth token (from ~/.claude/.credentials.json, or pasted from
       `claude setup-token`).
    2. Validate it against https://api.anthropic.com/api/oauth/usage and show
       your current session / weekly numbers (confirms the endpoint works).
    3. Prompt for WiFi SSID / password (+ optional timezone).
    4. Build & flash the firmware with PlatformIO (skip with -SkipFlash).
    5. Push WiFi + token to the board over USB serial into NVS.

.EXAMPLE
  ./installer/install.ps1                        # full install: validate, flash, provision
  ./installer/install.ps1 -Refresh               # token-only refresh (keeps WiFi, no flash)
  ./installer/install.ps1 -SkipFlash             # re-provision WiFi + token without flashing
  ./installer/install.ps1 -Port COM7 -Tz "AEST-10AEDT,M10.1.0,M4.1.0/3"
#>
[CmdletBinding()]
param(
  [string]$Port,
  [string]$Token,
  [string]$Tz = "UTC0",
  [switch]$SkipFlash,
  [switch]$SkipValidate,
  [switch]$Refresh        # token-only update: keep existing WiFi/tz, no flash
)

$ErrorActionPreference = "Stop"
if ($Refresh) { $SkipFlash = $true }
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$ProjectRoot = Split-Path -Parent $PSScriptRoot

function Write-Step($n, $msg) { Write-Host "`n[$n] $msg" -ForegroundColor Cyan }
function Write-Ok($msg)       { Write-Host "    $msg" -ForegroundColor Green }
function Write-Warn2($msg)    { Write-Host "    $msg" -ForegroundColor Yellow }

# --- recursively find an access-token-like property in a parsed JSON object ---
function Find-AccessToken($obj) {
  if ($null -eq $obj) { return $null }
  if ($obj -is [string]) { return $null }
  foreach ($p in $obj.PSObject.Properties) {
    $name = $p.Name.ToLower()
    if (($name -eq "accesstoken" -or ($name -like "*access*" -and $name -like "*token*")) -and $p.Value -is [string] -and $p.Value) {
      return $p.Value
    }
  }
  foreach ($p in $obj.PSObject.Properties) {
    if ($p.Value -and -not ($p.Value -is [string]) -and -not ($p.Value -is [ValueType])) {
      $r = Find-AccessToken $p.Value
      if ($r) { return $r }
    }
  }
  return $null
}

# --- derive a POSIX TZ string from the Windows PC's current timezone ---
function Convert-ToPosixTz {
  try {
    $tz = [System.TimeZoneInfo]::Local
    $baseWest = - $tz.BaseUtcOffset.TotalHours
    function Format-Offset([double]$h) {
      $sign = ''; if ($h -lt 0) { $sign = '-'; $h = -$h }
      $hh = [math]::Floor($h); $mm = [int][math]::Round(($h - $hh) * 60)
      if ($mm -eq 0) { return "$sign$hh" } else { return ("{0}{1}:{2:D2}" -f $sign, $hh, $mm) }
    }
    $std = "STD" + (Format-Offset $baseWest)
    if (-not $tz.SupportsDaylightSavingTime) { return $std }

    $now = Get-Date
    $rules = $tz.GetAdjustmentRules()
    $rule = $rules | Where-Object { $_.DateStart -le $now -and $_.DateEnd -ge $now } | Select-Object -First 1
    if (-not $rule) { $rule = $rules | Select-Object -Last 1 }
    if (-not $rule) { return $std }

    $ds = $rule.DaylightTransitionStart; $de = $rule.DaylightTransitionEnd
    if ($ds.IsFixedDateRule -or $de.IsFixedDateRule) { return $std }  # uncommon; skip DST

    $dstWest = $baseWest - $rule.DaylightDelta.TotalHours
    function Get-RuleStr($t) {
      $time = if ($t.TimeOfDay.Minute -eq 0) { "$($t.TimeOfDay.Hour)" }
              else { ("{0}:{1:D2}" -f $t.TimeOfDay.Hour, $t.TimeOfDay.Minute) }
      return ("M{0}.{1}.{2}/{3}" -f $t.Month, $t.Week, [int]$t.DayOfWeek, $time)
    }
    return $std + "DST" + (Format-Offset $dstWest) + "," + (Get-RuleStr $ds) + "," + (Get-RuleStr $de)
  } catch {
    return "UTC0"
  }
}

# --- find the COM port of a connected Espressif device (USB VID 303A) ---
function Find-EspPort {
  try {
    $m = Get-CimInstance -ClassName Win32_PnPEntity -ErrorAction Stop |
         Where-Object { $_.PNPDeviceID -match 'VID_303A' -and $_.Name -match '\(COM\d+\)' } |
         Select-Object -First 1
    if ($m -and $m.Name -match '\((COM\d+)\)') { return $Matches[1] }
  } catch { }
  return $null
}

# ============================================================ 1. token
Write-Step 1 "Obtaining OAuth token"
if (-not $Token) {
  $credPath = Join-Path $env:USERPROFILE ".claude\.credentials.json"
  if (Test-Path $credPath) {
    try {
      $cred = Get-Content $credPath -Raw | ConvertFrom-Json
      $Token = Find-AccessToken $cred
    } catch { Write-Warn2 "Could not parse $credPath : $_" }
  }
  if ($Token) {
    Write-Ok "Read token from ~/.claude/.credentials.json (prefix: $($Token.Substring(0,[Math]::Min(14,$Token.Length)))...)"
  } else {
    Write-Warn2 "No token found in ~/.claude/.credentials.json."
    Write-Host  "    Run 'claude setup-token' in another terminal (mints a long-lived token)," -ForegroundColor Yellow
    Write-Host  "    then paste it here." -ForegroundColor Yellow
    $sec = Read-Host "    Paste OAuth token (sk-ant-oat01-... or sk-ant-sid-...)" -AsSecureString
    $Token = [Runtime.InteropServices.Marshal]::PtrToStringAuto(
               [Runtime.InteropServices.Marshal]::SecureStringToBSTR($sec))
  }
}
if (-not $Token) { throw "No token available; aborting." }

# ============================================================ 2. validate
if (-not $SkipValidate) {
  Write-Step 2 "Validating token against the usage endpoint"
  $headers = @{
    "Authorization"  = "Bearer $Token"
    "anthropic-beta" = "oauth-2025-04-20"
    "accept"         = "*/*"
  }
  try {
    $resp = Invoke-RestMethod -Uri "https://api.anthropic.com/api/oauth/usage" `
              -Headers $headers -UserAgent "claude-code/1.0.0" -TimeoutSec 20
    function Pct($b) { if ($b -and $null -ne $b.utilization) { "{0:N0}%" -f $b.utilization } else { "n/a" } }
    Write-Ok ("Current session : {0}  (resets {1})" -f (Pct $resp.five_hour),        ($resp.five_hour.resets_at))
    Write-Ok ("Weekly all      : {0}  (resets {1})" -f (Pct $resp.seven_day),        ($resp.seven_day.resets_at))
    Write-Ok ("Weekly sonnet   : {0}  (resets {1})" -f (Pct $resp.seven_day_sonnet), ($resp.seven_day_sonnet.resets_at))
    if ($resp.PSObject.Properties.Name -contains "seven_day_opus" -and $resp.seven_day_opus) {
      Write-Ok ("Weekly opus     : {0}" -f (Pct $resp.seven_day_opus))
    }
  } catch {
    Write-Warn2 "Validation failed: $($_.Exception.Message)"
    $c = Read-Host "    Continue anyway? (y/N)"
    if ($c -ne "y") { throw "Aborted after validation failure." }
  }
}

# ============================================================ 3. wifi
if ($Refresh) {
  Write-Step 3 "Refresh mode: keeping existing WiFi, updating token only"
}
else {
Write-Step 3 "WiFi configuration"
$ssid = Read-Host "    WiFi SSID (2.4GHz)"
$passSec = Read-Host "    WiFi password" -AsSecureString
$pass = [Runtime.InteropServices.Marshal]::PtrToStringAuto(
          [Runtime.InteropServices.Marshal]::SecureStringToBSTR($passSec))
if (-not $PSBoundParameters.ContainsKey('Tz')) {
  $Tz = Convert-ToPosixTz
  Write-Ok ("Timezone (auto from Windows '{0}'): {1}" -f ([System.TimeZoneInfo]::Local.Id), $Tz)
  $tzIn = Read-Host "    Press Enter to accept, or type a POSIX TZ to override"
  if ($tzIn) { $Tz = $tzIn }
} else {
  Write-Ok "Timezone (from -Tz): $Tz"
}
}  # end: not -Refresh

# ============================================================ 4. flash
function Get-Pio {
  foreach ($c in @("pio","platformio")) {
    $cmd = Get-Command $c -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
  }
  $home1 = Join-Path $env:USERPROFILE ".platformio\penv\Scripts\pio.exe"
  if (Test-Path $home1) { return $home1 }
  return $null
}

if (-not $SkipFlash) {
  Write-Step 4 "Building & flashing firmware (PlatformIO)"
  $pio = Get-Pio
  if (-not $pio) { throw "PlatformIO CLI (pio) not found. Install it, or use VS Code PlatformIO, then re-run with -SkipFlash after flashing." }
  Push-Location $ProjectRoot
  try {
    & $pio run -t upload
    if ($LASTEXITCODE -ne 0) { throw "pio upload failed (exit $LASTEXITCODE)." }
    Write-Ok "Flashed."
  } finally { Pop-Location }
  Start-Sleep -Seconds 3   # let the board re-enumerate its USB CDC port
} else {
  Write-Step 4 "Skipping flash (-SkipFlash)"
}

# ============================================================ 5. provision over serial
Write-Step 5 "Provisioning the device over USB serial"
if (-not $Port) {
  $Port = Find-EspPort
  if ($Port) {
    Write-Ok "Auto-detected board (Espressif USB) on $Port"
  } else {
    $ports = @([System.IO.Ports.SerialPort]::GetPortNames() | Sort-Object)
    if ($ports.Count -eq 0) { throw "No serial ports found. Plug in the board over USB-C." }
    elseif ($ports.Count -eq 1) { $Port = $ports[0]; Write-Ok "Using $Port" }
    else {
      Write-Host "    No Espressif device auto-detected. Available ports: $($ports -join ', ')"
      $Port = Read-Host "    Which COM port is the board?"
    }
  }
}

# Build one-line JSON config (token stays local - never printed).
# Refresh = token only (the device keeps its stored WiFi/tz and merges this in).
if ($Refresh) {
  $cfg = [ordered]@{ token = $Token }
  if ($PSBoundParameters.ContainsKey('Tz')) { $cfg.tz = $Tz }
} else {
  $cfg = [ordered]@{ ssid = $ssid; pass = $pass; token = $Token; tz = $Tz }
}
$json = ($cfg | ConvertTo-Json -Compress)

function Resolve-Port([string]$preferred) {
  $esp = Find-EspPort                       # re-find by VID in case the COM number changed
  if ($esp) { return $esp }
  $names = @([System.IO.Ports.SerialPort]::GetPortNames())
  if ($names -contains $preferred) { return $preferred }
  if ($names.Count -ge 1) { return @($names | Sort-Object)[0] }
  return $preferred
}
function Open-DevPort([string]$name) {
  $p = New-Object System.IO.Ports.SerialPort($name, 115200, 'None', 8, 'One')
  $p.NewLine = "`n"; $p.ReadTimeout = 800; $p.WriteTimeout = 2000
  $p.DtrEnable = $true; $p.RtsEnable = $false
  $p.Open()
  return $p
}

Write-Ok "Sending config to $Port (the board may reset/re-enumerate on connect; retrying as needed)..."
$done = $false
for ($attempt = 1; $attempt -le 6 -and -not $done; $attempt++) {
  $cur = Resolve-Port $Port
  $sp = $null
  try {
    $sp = Open-DevPort $cur
    Start-Sleep -Milliseconds 2500   # allow reboot + USB re-enumeration to settle
    # Drain any banner lines (the board reads serial continuously while waiting).
    $d = (Get-Date).AddSeconds(3)
    while ((Get-Date) -lt $d) { try { $l = $sp.ReadLine(); if ($l) { Write-Host "    dev> $l" -ForegroundColor DarkGray } } catch [TimeoutException] { } }

    $sp.WriteLine($json)   # send config regardless of whether we saw PROVISION_READY

    $d = (Get-Date).AddSeconds(8)
    while ((Get-Date) -lt $d -and -not $done) {
      try {
        $l = $sp.ReadLine()
        if ($l) {
          Write-Host "    dev> $l" -ForegroundColor DarkGray
          if ($l -match "PROVISION_OK") { Write-Ok "Provisioned. The board will restart and show your usage."; $done = $true }
          elseif ($l -match "PROVISION_ERR") { throw "Device rejected config: $l" }
        }
      } catch [TimeoutException] { }
    }
  } catch [System.IO.IOException] {
    Write-Warn2 "Serial dropped (re-enumeration); retrying ($attempt/6)..."
  } catch [System.InvalidOperationException] {
    Write-Warn2 "Port closed unexpectedly; retrying ($attempt/6)..."
  } finally {
    if ($sp -and $sp.IsOpen) { try { $sp.Close() } catch { } }
  }
  if (-not $done) { Start-Sleep -Milliseconds 1200 }
}
if (-not $done) {
  Write-Warn2 "Could not confirm provisioning over serial."
  Write-Warn2 "Try: unplug/replug the board, then re-run with -SkipFlash. Or send the JSON manually (see README)."
}

Write-Host "`nDone." -ForegroundColor Green
