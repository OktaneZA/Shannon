#requires -Version 5.1
<#
.SYNOPSIS
  Installer for Shannon, the ESP32 Claude + Codex usage monitor.

  Discovers whichever providers are logged in on this PC, validates them, flashes
  the firmware, and provisions WiFi + tokens to the board over USB serial (NVS).
    - Claude: token from ~/.claude/.credentials.json (or `claude setup-token`).
    - Codex:  token + account from ~/.codex/auth.json (ChatGPT plan login).

.EXAMPLE
  ./installer/install.ps1                 # full install: discover, validate, flash, provision
  ./installer/install.ps1 -Refresh        # token-only refresh of BOTH providers (no flash)
  ./installer/install.ps1 -NoCodex        # Claude only
  ./installer/install.ps1 -CodexHome "$HOME\.codex-shannon"   # use a dedicated Codex login
  ./installer/install.ps1 -Port COM7 -Tz "AEST-10AEDT,M10.1.0,M4.1.0/3"
#>
[CmdletBinding()]
param(
  [string]$Port,
  [string]$Token,                                   # Claude token override
  [string]$CodexHome = (Join-Path $env:USERPROFILE ".codex"),
  [string]$Tz = "UTC0",
  [switch]$SkipFlash,
  [switch]$SkipValidate,
  [switch]$Refresh,                                 # token-only update, no flash
  [switch]$NoClaude,
  [switch]$NoCodex,
  [int]$ShortTokenWarnHours = 168,                  # warn if a token dies within a week
  [string]$ServiceUrl,                              # e.g. http://192.168.1.50:8787
  [string]$ServiceSecret                            # shared secret for that service
)

$ErrorActionPreference = "Stop"
if ($Refresh) { $SkipFlash = $true }
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$ProjectRoot = Split-Path -Parent $PSScriptRoot

function Write-Step($n, $msg) { Write-Host "`n[$n] $msg" -ForegroundColor Cyan }
function Write-Ok($msg)       { Write-Host "    $msg" -ForegroundColor Green }
function Write-Warn2($msg)    { Write-Host "    $msg" -ForegroundColor Yellow }
function Prefix($s) { if ($s) { $s.Substring(0, [Math]::Min(14, $s.Length)) + "..." } else { "" } }

# --- recursively find an access-token-like property in a parsed JSON object ---
function Find-AccessToken($obj) {
  if ($null -eq $obj -or $obj -is [string]) { return $null }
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

# --- decode the chatgpt_account_id claim from a Codex id_token JWT ---
function Get-CodexAccountIdFromJwt([string]$jwt) {
  try {
    $p = $jwt.Split('.')[1].Replace('-', '+').Replace('_', '/')
    switch ($p.Length % 4) { 2 { $p += '==' } 3 { $p += '=' } }
    $claims = [Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($p)) | ConvertFrom-Json
    return $claims.'https://api.openai.com/auth'.chatgpt_account_id
  } catch { return $null }
}

# --- read the Claude token + its expiry from .credentials.json ---
# The CLI login token is short-lived (~8h) and the device cannot self-renew it,
# so the expiry is surfaced to the user rather than silently provisioned.
function Get-ClaudeCreds {
  $credPath = Join-Path $env:USERPROFILE ".claude\.credentials.json"
  if (-not (Test-Path $credPath)) { return $null }
  try {
    $j = Get-Content $credPath -Raw | ConvertFrom-Json
    $tok = Find-AccessToken $j
    if (-not $tok) { return $null }
    $exp = $null
    if ($j.claudeAiOauth -and $j.claudeAiOauth.expiresAt) {
      $exp = [DateTimeOffset]::FromUnixTimeMilliseconds([int64]$j.claudeAiOauth.expiresAt).LocalDateTime
    }
    return @{ token = $tok; expires = $exp }
  } catch { Write-Warn2 "Could not parse $credPath : $_"; return $null }
}

# --- read Codex token + account from auth.json ---
function Get-CodexCreds([string]$codexHome) {
  $authPath = Join-Path $codexHome "auth.json"
  if (-not (Test-Path $authPath)) { return $null }
  try {
    $toks = (Get-Content $authPath -Raw | ConvertFrom-Json).tokens
    if (-not $toks -or -not $toks.access_token) { return $null }
    $acct = $toks.account_id
    if (-not $acct -and $toks.id_token) { $acct = Get-CodexAccountIdFromJwt $toks.id_token }
    return @{ token = $toks.access_token; account = $acct }
  } catch { Write-Warn2 "Could not parse $authPath : $_"; return $null }
}

# --- POSIX TZ from the Windows timezone ---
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
    if ($ds.IsFixedDateRule -or $de.IsFixedDateRule) { return $std }
    $dstWest = $baseWest - $rule.DaylightDelta.TotalHours
    function Get-RuleStr($t) {
      $time = if ($t.TimeOfDay.Minute -eq 0) { "$($t.TimeOfDay.Hour)" } else { ("{0}:{1:D2}" -f $t.TimeOfDay.Hour, $t.TimeOfDay.Minute) }
      return ("M{0}.{1}.{2}/{3}" -f $t.Month, $t.Week, [int]$t.DayOfWeek, $time)
    }
    return $std + "DST" + (Format-Offset $dstWest) + "," + (Get-RuleStr $ds) + "," + (Get-RuleStr $de)
  } catch { return "UTC0" }
}

function Find-EspPort {
  try {
    $m = Get-CimInstance -ClassName Win32_PnPEntity -ErrorAction Stop |
         Where-Object { $_.PNPDeviceID -match 'VID_303A' -and $_.Name -match '\(COM\d+\)' } |
         Select-Object -First 1
    if ($m -and $m.Name -match '\((COM\d+)\)') { return $Matches[1] }
  } catch { }
  return $null
}

# Service mode: the device fetches pre-digested usage from the companion service
# and stores NO credentials. The service owns the OAuth refresh, so the device
# never expires - which the direct-token modes below cannot achieve.
$ServiceMode = [bool]$ServiceUrl
if ($ServiceMode) { $ServiceUrl = $ServiceUrl.TrimEnd('/') }

# ============================================================ 1. discover providers
if ($ServiceMode) {
  Write-Step 1 "Service mode: $ServiceUrl"
  Write-Ok "No tokens will be sent to the device."
  if (-not $ServiceSecret) {
    $sec = Read-Host "    Shared secret for the service (hidden)" -AsSecureString
    $ServiceSecret = [Runtime.InteropServices.Marshal]::PtrToStringAuto(
                       [Runtime.InteropServices.Marshal]::SecureStringToBSTR($sec))
  }
}
else {
Write-Step 1 "Discovering providers"

# Claude
$claudeExpiry = $null
if (-not $NoClaude -and -not $Token) {
  $cc = Get-ClaudeCreds
  if ($cc) { $Token = $cc.token; $claudeExpiry = $cc.expires }
}
if ($NoClaude) { $Token = $null; $claudeExpiry = $null }
if ($Token) {
  Write-Ok "Claude: token found ($(Prefix $Token))"
  if ($claudeExpiry) {
    $hrs = ($claudeExpiry - (Get-Date)).TotalHours
    if ($hrs -lt 0) {
      Write-Warn2 "Claude: this token EXPIRED at $claudeExpiry - the device will show RE-AUTH immediately."
    } elseif ($hrs -lt $ShortTokenWarnHours) {
      Write-Warn2 ("Claude: this is your CLI login token; it expires in {0:N1}h (at {1})." -f $hrs, $claudeExpiry)
    }
    if ($hrs -lt $ShortTokenWarnHours) {
      Write-Warn2 "        The device holds a static copy and cannot renew it, so it will"
      Write-Warn2 "        show RE-AUTH once it expires. Re-run this with -Refresh to top it up."
      Write-Warn2 "        NOTE: a 'claude setup-token' token does NOT work here - the usage"
      Write-Warn2 "        endpoint returns 403 for it. Only the CLI login token is accepted."
    } else {
      Write-Ok ("Claude: token valid until {0} ({1:N0} days)." -f $claudeExpiry, ($hrs / 24))
    }
  }
}
elseif (-not $NoClaude) { Write-Warn2 "Claude: no token in ~/.claude/.credentials.json (run 'claude setup-token' to add later)" }

# Codex
$codexToken = $null; $codexAccount = $null
if (-not $NoCodex) {
  $cx = Get-CodexCreds $CodexHome
  if ($cx) { $codexToken = $cx.token; $codexAccount = $cx.account }
}
if ($codexToken) { Write-Ok "Codex:  token found ($(Prefix $codexToken)), account $codexAccount" }
elseif (-not $NoCodex) { Write-Warn2 "Codex:  no token in $CodexHome\auth.json (run 'codex login' to add later)" }

if (-not $Token -and -not $codexToken) {
  if ($Refresh) { throw "No provider tokens found to refresh." }
  Write-Warn2 "No provider tokens found automatically."
  $sec = Read-Host "    Paste a Claude OAuth token (or Enter to abort)" -AsSecureString
  $Token = [Runtime.InteropServices.Marshal]::PtrToStringAuto([Runtime.InteropServices.Marshal]::SecureStringToBSTR($sec))
  if (-not $Token) { throw "No tokens; aborting." }
}
}  # end of direct-token discovery

# ============================================================ 2. validate
if ($ServiceMode) {
  if (-not $SkipValidate) {
    Write-Step 2 "Validating the service"
    try {
      $u = Invoke-RestMethod -Uri "$ServiceUrl/usage" `
             -Headers @{ Authorization = "Bearer $ServiceSecret" } -TimeoutSec 20
      if (-not $u.providers -or $u.providers.Count -eq 0) {
        Write-Warn2 "Service reachable but returned no providers - seed it first (installer/Seed-Service.ps1)."
      }
      foreach ($p in $u.providers) {
        $rows = ($p.rows | ForEach-Object { "{0} {1}%" -f $_.label, $_.pct }) -join "   "
        Write-Ok ("{0,-7} [{1}]  {2}" -f $p.name, $p.plan, $rows)
      }
    } catch {
      $code = $null
      if ($_.Exception.Response) { $code = [int]$_.Exception.Response.StatusCode }
      if ($code -eq 401) { throw "Service rejected the secret (401). It must match SHARED_SECRET on the container." }
      throw "Cannot reach $ServiceUrl/usage - check the IP/port and that the container is running. ($($_.Exception.Message))"
    }
  }
}
elseif (-not $SkipValidate) {
  Write-Step 2 "Validating tokens against the usage endpoints"
  function Pct($b) { if ($b -and $null -ne $b.utilization) { "{0:N0}%" -f $b.utilization } else { "n/a" } }
  function PctI($b) { if ($b -and $null -ne $b.used_percent) { "$($b.used_percent)%" } else { "n/a" } }

  if ($Token) {
    try {
      $resp = Invoke-RestMethod -Uri "https://api.anthropic.com/api/oauth/usage" `
        -Headers @{ "Authorization" = "Bearer $Token"; "anthropic-beta" = "oauth-2025-04-20"; "accept" = "*/*" } `
        -UserAgent "claude-code/1.0.0" -TimeoutSec 20
      Write-Ok ("Claude  session : {0}   weekly: {1}   sonnet: {2}" -f (Pct $resp.five_hour), (Pct $resp.seven_day), (Pct $resp.seven_day_sonnet))
    } catch { Write-Warn2 "Claude validation failed: $($_.Exception.Message)" }
  }
  if ($codexToken) {
    try {
      $cr = Invoke-RestMethod -Uri "https://chatgpt.com/backend-api/wham/usage" `
        -Headers @{ "Authorization" = "Bearer $codexToken"; "ChatGPT-Account-Id" = $codexAccount; "accept" = "*/*" } `
        -UserAgent "codex-cli/1.0.0" -TimeoutSec 20
      Write-Ok ("Codex   plan: {0}   5h: {1}   weekly: {2}" -f $cr.plan_type, (PctI $cr.rate_limit.primary_window), (PctI $cr.rate_limit.secondary_window))
    } catch { Write-Warn2 "Codex validation failed: $($_.Exception.Message)" }
  }
}

# ============================================================ 3. wifi
if ($Refresh) {
  Write-Step 3 "Refresh mode: keeping existing WiFi, updating token(s) only"
}
else {
  Write-Step 3 "WiFi configuration"
  $ssid = Read-Host "    WiFi SSID (2.4GHz)"
  $passSec = Read-Host "    WiFi password" -AsSecureString
  $pass = [Runtime.InteropServices.Marshal]::PtrToStringAuto([Runtime.InteropServices.Marshal]::SecureStringToBSTR($passSec))
  if (-not $PSBoundParameters.ContainsKey('Tz')) {
    $Tz = Convert-ToPosixTz
    Write-Ok ("Timezone (auto from Windows '{0}'): {1}" -f ([System.TimeZoneInfo]::Local.Id), $Tz)
    $tzIn = Read-Host "    Press Enter to accept, or type a POSIX TZ to override"
    if ($tzIn) { $Tz = $tzIn }
  } else {
    Write-Ok "Timezone (from -Tz): $Tz"
  }
}

# ============================================================ 4. flash
function Get-Pio {
  foreach ($c in @("pio", "platformio")) {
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
  if (-not $pio) { throw "PlatformIO CLI (pio) not found. Install it, or use VS Code PlatformIO, then re-run with -SkipFlash." }
  Push-Location $ProjectRoot
  try {
    & $pio run -t upload
    if ($LASTEXITCODE -ne 0) { throw "pio upload failed (exit $LASTEXITCODE)." }
    Write-Ok "Flashed."
  } finally { Pop-Location }
  Start-Sleep -Seconds 3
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

# Build one-line JSON config (tokens stay local - never printed).
$cfg = [ordered]@{}
if (-not $Refresh) { $cfg.ssid = $ssid; $cfg.pass = $pass }
if ($ServiceMode) {
  # Deliberately no tokens: the firmware clears any stored credentials when it
  # sees service_url, so the device keeps nothing sensitive in NVS.
  $cfg.service_url = $ServiceUrl
  $cfg.service_secret = $ServiceSecret
} else {
  if ($Token)      { $cfg.token = $Token }
  if ($codexToken) { $cfg.codex_token = $codexToken; $cfg.codex_account = $codexAccount }
}
if (-not $Refresh -or $PSBoundParameters.ContainsKey('Tz')) { $cfg.tz = $Tz }
$json = ($cfg | ConvertTo-Json -Compress)

function Resolve-Port([string]$preferred) {
  $esp = Find-EspPort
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
    Start-Sleep -Milliseconds 2500
    $d = (Get-Date).AddSeconds(3)
    while ((Get-Date) -lt $d) { try { $l = $sp.ReadLine(); if ($l) { Write-Host "    dev> $l" -ForegroundColor DarkGray } } catch [TimeoutException] { } }

    $sp.WriteLine($json)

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
