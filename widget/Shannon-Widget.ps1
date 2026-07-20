#requires -Version 5.1
<#
.SYNOPSIS
  Floating desktop widget showing the same usage data as the Shannon device.

  Reads from the companion service on the NAS, so it needs no credentials of its
  own - exactly like the device. Borderless, always-on-top, drag anywhere to move.

.EXAMPLE
  ./widget/Shannon-Widget.ps1 -ServiceUrl http://192.168.1.50:8787
  # prompts for the secret, then floats until closed

.EXAMPLE
  ./widget/Shannon-Widget.ps1 -ServiceUrl http://192.168.1.50:8787 -Secret s3cret -Save
  # remembers the settings so future launches need no arguments

.NOTES
  Drag        : click anywhere and move
  Close       : the x, or Esc
  Refresh now : double-click the window
#>
[CmdletBinding()]
param(
  [string]$ServiceUrl,
  [string]$Secret,
  [int]$IntervalSeconds = 300,
  [switch]$Save,
  [double]$Opacity = 0.96
)

$ErrorActionPreference = "Stop"
Add-Type -AssemblyName PresentationFramework, PresentationCore, WindowsBase

$ConfigPath = Join-Path $env:APPDATA "Shannon\widget.json"

# ---- settings: parameters win, else fall back to whatever was saved ----
if (Test-Path $ConfigPath) {
  try {
    $saved = Get-Content $ConfigPath -Raw | ConvertFrom-Json
    if (-not $ServiceUrl) { $ServiceUrl = $saved.serviceUrl }
    if (-not $Secret)     { $Secret     = $saved.secret }
    if (-not $PSBoundParameters.ContainsKey('IntervalSeconds') -and $saved.intervalSeconds) {
      $IntervalSeconds = [int]$saved.intervalSeconds
    }
  } catch { }
}

if (-not $ServiceUrl) {
  $ServiceUrl = Read-Host "Service URL (e.g. http://192.168.1.50:8787)"
}
$ServiceUrl = $ServiceUrl.TrimEnd('/')
if (-not $Secret) {
  $sec = Read-Host "Shared secret (hidden)" -AsSecureString
  $Secret = [Runtime.InteropServices.Marshal]::PtrToStringAuto(
              [Runtime.InteropServices.Marshal]::SecureStringToBSTR($sec))
}

if ($Save) {
  New-Item -ItemType Directory -Force (Split-Path $ConfigPath) | Out-Null
  @{ serviceUrl = $ServiceUrl; secret = $Secret; intervalSeconds = $IntervalSeconds } |
    ConvertTo-Json | Set-Content $ConfigPath -Encoding utf8
  Write-Host "Saved to $ConfigPath (contains the shared secret in plain text)" -ForegroundColor Yellow
}

# ---- window ----
[xml]$xaml = @'
<Window xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"
        xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml"
        Title="Shannon" SizeToContent="Height" Width="320"
        WindowStyle="None" AllowsTransparency="True" Background="Transparent"
        Topmost="True" ShowInTaskbar="False" ResizeMode="NoResize"
        WindowStartupLocation="Manual">
  <Border CornerRadius="10" Background="#F0161A20" BorderBrush="#2C333D" BorderThickness="1">
    <Border.Effect>
      <DropShadowEffect BlurRadius="18" ShadowDepth="2" Opacity="0.5" Color="#000000"/>
    </Border.Effect>
    <StackPanel Margin="14,11,14,12">
      <Grid Margin="0,0,0,10">
        <TextBlock x:Name="TitleText" Text="S H A N N O N" Foreground="#E8A33D"
                   FontFamily="Consolas" FontSize="11"
                   HorizontalAlignment="Left" VerticalAlignment="Center"/>
        <TextBlock x:Name="CloseBtn" Text="&#215;" Foreground="#5B6672"
                   FontFamily="Segoe UI" FontSize="15" Cursor="Hand"
                   HorizontalAlignment="Right" VerticalAlignment="Center"/>
      </Grid>
      <StackPanel x:Name="Body"/>
      <TextBlock x:Name="FooterText" Text="" Foreground="#5B6672"
                 FontFamily="Consolas" FontSize="10" Margin="0,10,0,0"/>
    </StackPanel>
  </Border>
</Window>
'@

$reader = New-Object System.Xml.XmlNodeReader $xaml
$win = [Windows.Markup.XamlReader]::Load($reader)
$win.Opacity = $Opacity

$Body       = $win.FindName("Body")
$FooterText = $win.FindName("FooterText")
$CloseBtn   = $win.FindName("CloseBtn")

# Bottom-right of the work area. Launched hidden at login the work area can come
# back degenerate, so fall back to the virtual screen and clamp on-screen -
# otherwise the window is placed off-display and looks like it never started.
$winW = 320
$winH = 300
$wa = [System.Windows.SystemParameters]::WorkArea
$right  = if ($wa.Right  -gt 100) { $wa.Right }  else { [System.Windows.SystemParameters]::VirtualScreenWidth }
$bottom = if ($wa.Bottom -gt 100) { $wa.Bottom } else { [System.Windows.SystemParameters]::VirtualScreenHeight }
if ($right  -lt 200) { $right  = 1280 }
if ($bottom -lt 200) { $bottom = 800 }

$left = $right - $winW - 24
$top  = $bottom - $winH - 20
if ($left -lt 0) { $left = 0 }
if ($top  -lt 0) { $top  = 0 }
$win.Left = $left
$win.Top  = $top

# ---- helpers ----
function New-Text($text, $color, $size, $family = "Consolas") {
  $t = New-Object Windows.Controls.TextBlock
  $t.Text = $text
  $t.Foreground = [Windows.Media.BrushConverter]::new().ConvertFromString($color)
  $t.FontSize = $size
  $t.FontFamily = New-Object Windows.Media.FontFamily $family
  return $t
}

# Same thresholds the device uses, so the two always agree.
function Get-PctColor([double]$pct) {
  if ($pct -ge 80) { return "#E06C66" }
  if ($pct -ge 50) { return "#E8A33D" }
  return "#4FB3A2"
}

$script:BarWidth = 292   # window width minus horizontal margins

function Add-Bar($panel, [double]$pct, $color) {
  $track = New-Object Windows.Controls.Border
  $track.Height = 7
  $track.CornerRadius = [Windows.CornerRadius]::new(3.5)
  $track.Background = [Windows.Media.BrushConverter]::new().ConvertFromString("#232932")
  $track.Margin = [Windows.Thickness]::new(0, 5, 0, 0)
  $track.HorizontalAlignment = "Stretch"

  $fill = New-Object Windows.Controls.Border
  $fill.Height = 7
  $fill.CornerRadius = [Windows.CornerRadius]::new(3.5)
  $fill.Background = [Windows.Media.BrushConverter]::new().ConvertFromString($color)
  $fill.HorizontalAlignment = "Left"
  # clamp so a >100% reading cannot overflow the track
  $fill.Width = [Math]::Max(3, [Math]::Min(100, $pct) / 100 * $script:BarWidth)

  $track.Child = $fill
  $panel.Children.Add($track) | Out-Null
}

function Set-Status($msg, $color) {
  $FooterText.Text = $msg
  $FooterText.Foreground = [Windows.Media.BrushConverter]::new().ConvertFromString($color)
}

# ---- refresh ----
function Update-Widget {
  try {
    $u = Invoke-RestMethod -Uri "$ServiceUrl/usage" `
           -Headers @{ Authorization = "Bearer $Secret" } -TimeoutSec 8
  } catch {
    $code = $null
    if ($_.Exception.Response) { $code = [int]$_.Exception.Response.StatusCode }
    if ($code -eq 401) { Set-Status "auth rejected - check the secret" "#E06C66" }
    else               { Set-Status "offline - $ServiceUrl" "#E06C66" }
    return          # keep the last good values on screen
  }

  $Body.Children.Clear()

  if (-not $u.providers -or @($u.providers).Count -eq 0) {
    $Body.Children.Add((New-Text "No providers - service not seeded" "#98A2AF" 11)) | Out-Null
    Set-Status "checked $(Get-Date -Format 'HH:mm')" "#5B6672"
    return
  }

  $first = $true
  foreach ($p in $u.providers) {
    $block = New-Object Windows.Controls.StackPanel
    $block.Margin = [Windows.Thickness]::new(0, $(if ($first) { 0 } else { 12 }), 0, 0)
    $first = $false

    $head = New-Object Windows.Controls.Grid
    $name = New-Text $p.name "#E6EAF0" 14
    $name.FontWeight = "Bold"
    $name.HorizontalAlignment = "Left"
    $plan = New-Text $p.plan "#5B6672" 10
    $plan.HorizontalAlignment = "Right"
    $plan.VerticalAlignment = "Center"
    $head.Children.Add($name) | Out-Null
    $head.Children.Add($plan) | Out-Null
    $block.Children.Add($head) | Out-Null

    foreach ($r in $p.rows) {
      $pct = [double]$r.pct
      $col = Get-PctColor $pct

      # Label and a large percentage share a line; the bar sits under both.
      $line = New-Object Windows.Controls.Grid
      $line.Margin = [Windows.Thickness]::new(0, 10, 0, 0)
      $lbl = New-Text $r.label "#B8C2CF" 13
      $lbl.HorizontalAlignment = "Left"
      $lbl.VerticalAlignment = "Bottom"
      $lbl.Margin = [Windows.Thickness]::new(0, 0, 0, 3)
      $lbl.TextWrapping = "NoWrap"
      $val = New-Text ("{0:N0}%" -f $pct) $col 20
      $val.FontWeight = "Bold"
      $val.HorizontalAlignment = "Right"
      $val.VerticalAlignment = "Bottom"
      $line.Children.Add($lbl) | Out-Null
      $line.Children.Add($val) | Out-Null

      $block.Children.Add($line) | Out-Null
      Add-Bar $block $pct $col
    }
    $Body.Children.Add($block) | Out-Null
  }

  $errCount = 0
  if ($u.errors) { $errCount = @($u.errors.PSObject.Properties).Count }
  if ($errCount -gt 0) { Set-Status "$(Get-Date -Format 'HH:mm') - $errCount provider error(s)" "#E8A33D" }
  else                 { Set-Status "updated $(Get-Date -Format 'HH:mm')" "#5B6672" }
}

# ---- interaction ----
$win.Add_MouseLeftButtonDown({ $win.DragMove() })
$win.Add_MouseDoubleClick({ Update-Widget })
$CloseBtn.Add_MouseLeftButtonUp({ $win.Close() })
$win.Add_KeyDown({ if ($_.Key -eq 'Escape') { $win.Close() } })

$timer = New-Object Windows.Threading.DispatcherTimer
$timer.Interval = [TimeSpan]::FromSeconds([Math]::Max(15, $IntervalSeconds))
$timer.Add_Tick({ Update-Widget })
$timer.Start()

$win.Add_SourceInitialized({ Update-Widget })
$win.Add_Closed({ $timer.Stop() })

# A process started hidden (the login launcher uses wscript with a hidden window)
# can have its first window suppressed, so force it visible once content renders.
$win.Add_ContentRendered({
  $win.Visibility = [Windows.Visibility]::Visible
  $win.WindowState = [Windows.WindowState]::Normal
  $win.Show()
  $win.Activate()
  $win.Topmost = $true
})

[void]$win.ShowDialog()
