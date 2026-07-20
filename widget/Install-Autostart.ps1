#requires -Version 5.1
<#
.SYNOPSIS
  Make the Shannon widget open automatically when you log in.

.DESCRIPTION
  Drops a tiny .vbs launcher into your Startup folder. VBS is used rather than a
  plain shortcut because it can start PowerShell fully hidden - a shortcut to
  powershell.exe flashes a console window at every login.

  Requires the widget settings to be saved first, since a hidden process cannot
  prompt for the shared secret:
      ./widget/Shannon-Widget.ps1 -ServiceUrl http://192.168.1.50:8787 -Save

.EXAMPLE
  ./widget/Install-Autostart.ps1
  ./widget/Install-Autostart.ps1 -Uninstall
#>
[CmdletBinding()]
param(
  [switch]$Uninstall,
  [string]$WidgetPath
)

$ErrorActionPreference = "Stop"

# $PSScriptRoot is not populated in param defaults when invoked via -File.
if (-not $WidgetPath) {
  $here = if ($PSScriptRoot) { $PSScriptRoot } else { Split-Path -Parent $MyInvocation.MyCommand.Path }
  $WidgetPath = Join-Path $here "Shannon-Widget.ps1"
}

$startup  = [Environment]::GetFolderPath('Startup')
$launcher = Join-Path $startup "Shannon-Widget.vbs"

if ($Uninstall) {
  if (Test-Path $launcher) {
    Remove-Item $launcher -Force
    Write-Host "Removed $launcher" -ForegroundColor Green
    Write-Host "The widget will no longer start at login." -ForegroundColor Green
  } else {
    Write-Host "Not installed - nothing to remove." -ForegroundColor Yellow
  }
  return
}

if (-not (Test-Path $WidgetPath)) { throw "Widget not found at $WidgetPath" }
$WidgetPath = (Resolve-Path $WidgetPath).Path

# A hidden launch cannot prompt, so the settings must already be saved.
$cfg = Join-Path $env:APPDATA "Shannon\widget.json"
if (-not (Test-Path $cfg)) {
  Write-Host "No saved settings at $cfg" -ForegroundColor Yellow
  Write-Host "Run this once first, so the widget starts without prompting:" -ForegroundColor Yellow
  Write-Host "    ./widget/Shannon-Widget.ps1 -ServiceUrl http://YOUR-NAS:8787 -Save" -ForegroundColor Yellow
  throw "Settings not saved; autostart would hang invisibly at login."
}

# VBS escapes a double quote by doubling it.
$q = '""'
$cmd = "powershell.exe -NoProfile -WindowStyle Hidden -ExecutionPolicy Bypass -File ${q}$WidgetPath${q}"

# Run style 1 (normal), NOT 0 (hidden): a process started with SW_HIDE has that
# show-state applied to its first window, so WPF creates the widget hidden and it
# never renders. PowerShell's own -WindowStyle Hidden suppresses the console
# instead, which leaves the WPF window free to display.
$vbs = @"
' Launches the Shannon usage widget at login, without a console window.
' Created by widget/Install-Autostart.ps1 - safe to delete to disable.
Set shell = CreateObject("WScript.Shell")
shell.Run "$cmd", 1, False
"@

Set-Content -Path $launcher -Value $vbs -Encoding ASCII
Write-Host "Installed $launcher" -ForegroundColor Green
Write-Host "Launches: $WidgetPath" -ForegroundColor DarkGray
Write-Host "`nThe widget will now open automatically at login." -ForegroundColor Green
Write-Host "Remove it with:  ./widget/Install-Autostart.ps1 -Uninstall" -ForegroundColor DarkGray
