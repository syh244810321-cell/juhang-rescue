param(
  [string]$Port = "",
  [int]$Seconds = 90
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$logFile = Join-Path $root ("map_serial_" + (Get-Date -Format "yyyyMMdd_HHmmss") + ".log")

if (-not $Port) {
  $ports = [System.IO.Ports.SerialPort]::GetPortNames()
  if (-not $ports -or $ports.Count -eq 0) {
    Write-Host "[X] No serial port found." -ForegroundColor Red
    Write-Host "    Plug the ESP32 board into USB (CH340 driver), then run this again."
    exit 1
  }
  if ($ports.Count -eq 1) {
    $Port = $ports[0]
  } else {
    Write-Host "Several serial ports found:"
    for ($i = 0; $i -lt $ports.Count; $i++) { Write-Host ("  [{0}] {1}" -f $i, $ports[$i]) }
    $sel = Read-Host "Type the number of the ESP32 port"
    $Port = $ports[[int]$sel]
  }
}

Write-Host ""
Write-Host "=== capturing $Port @ 115200 for $Seconds s ===" -ForegroundColor Cyan
Write-Host "Opening the port resets the board, so you will see the boot log first." -ForegroundColor DarkGray
Write-Host ""
Write-Host "WHAT TO DO while it captures:" -ForegroundColor Yellow
Write-Host "  1. wait for the boot log to settle, then swipe to the MAP screen (screen5)"
Write-Host "  2. drag the zoom slider to zoom IN by one step, let go, WAIT until the map snaps"
Write-Host "  3. drag it to zoom OUT by one step, let go, WAIT until the map snaps"
Write-Host "  4. press Q here to stop early"
Write-Host ""

$sp = New-Object System.IO.Ports.SerialPort $Port, 115200, 'None', 8, 'One'
$sp.ReadTimeout = 200
try {
  $sp.Open()
} catch {
  Write-Host ("[X] cannot open {0}: {1}" -f $Port, $_.Exception.Message) -ForegroundColor Red
  Write-Host "    Close any other serial monitor (pio device monitor / VSCode) first."
  exit 1
}

$sw = [Diagnostics.Stopwatch]::StartNew()
$sb = New-Object System.Text.StringBuilder
$buf = ""
$keep = 0
$stop = $false

while (-not $stop -and $sw.Elapsed.TotalSeconds -lt $Seconds) {
  try {
    if ([Console]::KeyAvailable) {
      $k = [Console]::ReadKey($true)
      if ($k.Key -eq 'Q' -or $k.Key -eq 'q') { $stop = $true }
    }
  } catch { }

  $chunk = $null
  try { $chunk = $sp.ReadExisting() } catch { }
  if ($chunk) {
    $buf += $chunk
    while ($true) {
      $i = $buf.IndexOf("`n")
      if ($i -lt 0) { break }
      $line = $buf.Substring(0, $i).TrimEnd("`r")
      $buf = $buf.Substring($i + 1)
      if ($line.Length -gt 0) {
        $ts = $sw.Elapsed.TotalSeconds.ToString("0.000").PadLeft(9)
        $stamp = "[$ts] $line"
        Write-Host $stamp
        [void]$sb.AppendLine($stamp)
        if ($line -match "\[MAP\]") { $keep++ }
      }
    }
  } else {
    Start-Sleep -Milliseconds 30
  }
}

try { $sp.Close() } catch { }

[System.IO.File]::WriteAllText($logFile, $sb.ToString(), (New-Object System.Text.UTF8Encoding($false)))

Write-Host ""
Write-Host ("=== saved: {0} ===" -f $logFile) -ForegroundColor Green
Write-Host ("lines with [MAP]: {0}" -f $keep)
if ($keep -eq 0) {
  Write-Host "[!] No [MAP] lines captured." -ForegroundColor Yellow
  Write-Host "    1) are you ON the map screen (screen5) while zooming?"
  Write-Host "    2) press the board RST button and try again"
  Write-Host "    3) make sure no other monitor has the port open"
}
