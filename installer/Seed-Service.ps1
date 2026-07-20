#requires -Version 5.1
<#
.SYNOPSIS
  Seed the Shannon usage service with provider credentials.

  The service refreshes the Claude token itself from then on, so this normally
  runs ONCE. Re-run it only if the refresh chain breaks (credentials lost, the
  login revoked, or the Codex token expires).

.DESCRIPTION
  IMPORTANT - the Claude refresh token ROTATES on every use, so exactly ONE
  service may own the chain at a time. After seeding the NAS, do not run a
  second copy of the service against the same credentials: whichever refreshes
  first invalidates the other, and the loser needs a re-seed.

  Use a DEDICATED Claude login so rotation never disturbs your desktop CLI:
      $env:CLAUDE_CONFIG_DIR = "$env:USERPROFILE\.claude-shannon"
      claude login

.EXAMPLE
  ./installer/Seed-Service.ps1 -ServiceUrl http://192.168.1.50:8787 -Secret my-secret

.EXAMPLE
  # Transfer a chain that already lives in a service-format credentials.json
  ./installer/Seed-Service.ps1 -ServiceUrl http://192.168.1.50:8787 -Secret my-secret `
      -CredentialsFile C:\path\to\credentials.json
#>
[CmdletBinding()]
param(
  [Parameter(Mandatory = $true)][string]$ServiceUrl,
  [string]$Secret,
  [string]$ConfigDir = (Join-Path $env:USERPROFILE ".claude-shannon"),
  [string]$CredentialsFile,
  [string]$CodexHome = (Join-Path $env:USERPROFILE ".codex"),
  [switch]$NoCodex
)

$ErrorActionPreference = "Stop"
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

function Write-Step($n, $m) { Write-Host "`n[$n] $m" -ForegroundColor Cyan }
function Write-Ok($m)       { Write-Host "    $m" -ForegroundColor Green }
function Write-Warn2($m)    { Write-Host "    $m" -ForegroundColor Yellow }

$ServiceUrl = $ServiceUrl.TrimEnd('/')
if (-not $Secret) {
  $sec = Read-Host "Shared secret (hidden)" -AsSecureString
  $Secret = [Runtime.InteropServices.Marshal]::PtrToStringAuto(
              [Runtime.InteropServices.Marshal]::SecureStringToBSTR($sec))
}

# ---------------------------------------------------------------- 1. gather
Write-Step 1 "Collecting credentials"

$claude = $null
if ($CredentialsFile) {
  if (-not (Test-Path $CredentialsFile)) { throw "No such file: $CredentialsFile" }
  $j = Get-Content $CredentialsFile -Raw | ConvertFrom-Json
  # Accept either the service format or a Claude login .credentials.json
  if ($j.claude.refreshToken)      { $claude = $j.claude }
  elseif ($j.claudeAiOauth)        { $claude = $j.claudeAiOauth }
  if (-not $claude) { throw "Could not find a Claude refresh token in $CredentialsFile" }
  Write-Ok "Claude: refresh token from $CredentialsFile"
}
else {
  $credPath = Join-Path $ConfigDir ".credentials.json"
  if (-not (Test-Path $credPath)) {
    Write-Warn2 "No dedicated login at $credPath"
    Write-Warn2 "Create one so rotation never touches your main CLI session:"
    Write-Warn2 "    `$env:CLAUDE_CONFIG_DIR = `"$ConfigDir`""
    Write-Warn2 "    claude login"
    throw "No Claude credentials to seed."
  }
  if ((Resolve-Path $ConfigDir).Path -eq (Resolve-Path (Join-Path $env:USERPROFILE ".claude")).Path) {
    throw "Refusing to seed from your MAIN ~/.claude login - rotation would break your CLI session."
  }
  $claude = (Get-Content $credPath -Raw | ConvertFrom-Json).claudeAiOauth
  Write-Ok "Claude: refresh token from $ConfigDir"
}

$codex = $null
if (-not $NoCodex) {
  $authPath = Join-Path $CodexHome "auth.json"
  if (Test-Path $authPath) {
    try {
      $toks = (Get-Content $authPath -Raw | ConvertFrom-Json).tokens
      if ($toks.access_token) {
        $acct = $toks.account_id
        if (-not $acct -and $toks.id_token) {
          $p = $toks.id_token.Split('.')[1].Replace('-', '+').Replace('_', '/')
          switch ($p.Length % 4) { 2 { $p += '==' } 3 { $p += '=' } }
          $acct = ([Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($p)) |
                   ConvertFrom-Json).'https://api.openai.com/auth'.chatgpt_account_id
        }
        $codex = @{ accessToken = $toks.access_token; accountId = $acct }
        Write-Ok "Codex:  token found, account $acct"
      }
    } catch { Write-Warn2 "Could not parse $authPath : $_" }
  }
  if (-not $codex) { Write-Warn2 "Codex:  no token at $authPath (skipping)" }
}

# ---------------------------------------------------------------- 2. reachable?
Write-Step 2 "Checking the service"
try {
  $h = Invoke-RestMethod -Uri "$ServiceUrl/health" -TimeoutSec 15
  Write-Ok "Reachable. last_poll=$($h.last_poll)"
} catch {
  throw "Cannot reach $ServiceUrl/health - check the IP, port and that the container is running. ($($_.Exception.Message))"
}

# ---------------------------------------------------------------- 3. seed
Write-Step 3 "Seeding"

# expiresAt = 0 forces the service to refresh immediately, which proves the
# refresh chain works now rather than failing silently in 8 hours.
$payload = @{ claude = @{
                accessToken  = ""
                refreshToken = $claude.refreshToken
                expiresAt    = 0 } }
if ($codex) { $payload.codex = $codex }

try {
  $r = Invoke-RestMethod -Uri "$ServiceUrl/seed" -Method POST `
        -Body ($payload | ConvertTo-Json -Compress -Depth 5) `
        -ContentType "application/json" `
        -Headers @{ Authorization = "Bearer $Secret" } -TimeoutSec 60
} catch {
  $code = $null
  if ($_.Exception.Response) { $code = [int]$_.Exception.Response.StatusCode }
  if ($code -eq 401) { throw "Rejected (401) - the shared secret does not match SHARED_SECRET on the container." }
  throw "Seed failed: $($_.Exception.Message)"
}

if ($r.errors -and $r.errors.PSObject.Properties.Count -gt 0) {
  Write-Warn2 "Seeded, but the service reported errors:"
  $r.errors.PSObject.Properties | ForEach-Object { Write-Warn2 "  $($_.Name): $($_.Value)" }
  if ("$($r.errors.Claude)" -match "invalid_grant|refresh failed") {
    Write-Warn2 ""
    Write-Warn2 "That refresh token was already spent - each refresh invalidates the last."
    Write-Warn2 "Mint a fresh chain and re-run:"
    Write-Warn2 "    `$env:CLAUDE_CONFIG_DIR = `"$ConfigDir`""
    Write-Warn2 "    claude login"
  }
} else {
  Write-Ok "Seeded cleanly."
}

# ---------------------------------------------------------------- 4. verify
Write-Step 4 "Verifying live usage"
try {
  $u = Invoke-RestMethod -Uri "$ServiceUrl/usage" -Headers @{ Authorization = "Bearer $Secret" } -TimeoutSec 30
  if (-not $u.providers -or $u.providers.Count -eq 0) {
    Write-Warn2 "No providers returned yet. Check the container log."
  }
  foreach ($p in $u.providers) {
    $rows = ($p.rows | ForEach-Object { "{0} {1}%" -f $_.label, $_.pct }) -join "   "
    Write-Ok ("{0,-7} [{1}]  {2}" -f $p.name, $p.plan, $rows)
  }
  Write-Host "`nThe service now refreshes on its own - this PC is no longer required." -ForegroundColor Green
  Write-Host "Give the device this URL and secret when provisioning:" -ForegroundColor Green
  Write-Host "    $ServiceUrl" -ForegroundColor Green
} catch {
  Write-Warn2 "Could not read usage: $($_.Exception.Message)"
}
