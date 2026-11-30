param(
  [string]$LogFile = ""
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot

if (-not $LogFile) {
  $f = Get-ChildItem -Path $root -Filter "map_serial_*.log" -ErrorAction SilentlyContinue |
       Sort-Object LastWriteTime -Descending | Select-Object -First 1
  if (-not $f) {
    Write-Host "[X] no map_serial_*.log found in $root" -ForegroundColor Red
    exit 1
  }
  $LogFile = $f.FullName
}

$reportPath = Join-Path ([IO.Path]::GetDirectoryName($LogFile)) ([IO.Path]::GetFileNameWithoutExtension($LogFile) + ".report.txt")
$script:report = New-Object System.Text.StringBuilder

function Say {
  param([string]$s, [string]$color = "")
  if ($color) { Write-Host $s -ForegroundColor $color } else { Write-Host $s }
  [void]$script:report.AppendLine($s)
}

$lines = Get-Content -LiteralPath $LogFile -Encoding UTF8
Say ""
Say ("log file : " + $LogFile)
Say ("raw lines: " + $lines.Count)

$reLine   = '^\[\s*([0-9]+\.[0-9]+)\]\s*(.*)$'
$reTile   = '\[MAP\] tile (-?[0-9]+),(-?[0-9]+) z([0-9]+) bytes=([0-9]+)'
$reTarget = '\[MAP\] slider target -> ([0-9]+) \(disp ([0-9]+)\)'
$rePinch  = '\[MAP\] pinch zoom (in|out) -> ([0-9]+)'
$reDone   = '\[MAP\] fetch done fetched=([0-9]+) fail=([0-9]+) retry=([0-9]+)'
$reSnap   = '\[MAP\] zoom snapped -> ([0-9]+)'
$reEnter  = '\[MAP\] screen5 enter'
$reTShort = '\[MAP\] tile (-?[0-9]+),(-?[0-9]+) short total=([0-9]+)'
$reTHttp  = '\[MAP\] tile http=([0-9]+)'
$reTErr   = '\[MAP\] tile decode err=([0-9]+)'

$ev = New-Object System.Collections.Generic.List[object]
foreach ($ln in $lines) {
  $m = [regex]::Match($ln, $reLine)
  if (-not $m.Success) { continue }
  $t = [double]$m.Groups[1].Value
  $body = $m.Groups[2].Value

  if ($body -match $reTarget) {
    $ev.Add([pscustomobject]@{ t=$t; k='target'; z=[int]$Matches[1]; dispz=[int]$Matches[2]; tiles=$null })
  } elseif ($body -match $rePinch) {
    $ev.Add([pscustomobject]@{ t=$t; k='target'; z=[int]$Matches[2]; dispz=-1; tiles=$null })
  } elseif ($body -match $reTile) {
    $ev.Add([pscustomobject]@{ t=$t; k='tile'; x=[int]$Matches[1]; y=[int]$Matches[2]; z=[int]$Matches[3]; bytes=[int]$Matches[4] })
  } elseif ($body -match $reDone) {
    $ev.Add([pscustomobject]@{ t=$t; k='done'; fetched=[int]$Matches[1]; fail=[int]$Matches[2]; retry=[int]$Matches[3] })
  } elseif ($body -match $reSnap) {
    $ev.Add([pscustomobject]@{ t=$t; k='snap'; z=[int]$Matches[1] })
  } elseif ($body -match $reEnter) {
    $ev.Add([pscustomobject]@{ t=$t; k='enter' })
  } elseif ($body -match $reTShort) {
    $ev.Add([pscustomobject]@{ t=$t; k='bad'; why=("short total=" + $Matches[3]) })
  } elseif ($body -match $reTHttp) {
    $ev.Add([pscustomobject]@{ t=$t; k='bad'; why=("http=" + $Matches[1]) })
  } elseif ($body -match $reTErr) {
    $ev.Add([pscustomobject]@{ t=$t; k='bad'; why=("decode err=" + $Matches[1]) })
  }
}

$nEnter = @($ev | Where-Object { $_.k -eq 'enter' }).Count
Say ("[MAP] events parsed: " + $ev.Count)
Say ("map screen enters : " + $nEnter)

if ($ev.Count -eq 0) {
  Say ""
  Say "[!] Nothing to analyse. The device did not print any [MAP] line." "Yellow"
  Say "    Make sure you were ON the map screen (screen5) while zooming."
  [IO.File]::WriteAllText($reportPath, $script:report.ToString(), (New-Object System.Text.UTF8Encoding($false)))
  Say ("report written: " + $reportPath) "Green"
  exit 0
}

$gestures = New-Object System.Collections.Generic.List[object]
$cur = $null
foreach ($e in $ev) {
  if ($e.k -eq 'target') {
    if ($cur) { $gestures.Add($cur) }
    $cur = [pscustomobject]@{
      startT=$e.t; fromZ=$e.dispz; toZ=$e.z
      tiles=New-Object System.Collections.Generic.List[object]
      firstTileT=$null; doneT=$null; snapT=$null
    }
  } elseif ($e.k -eq 'tile' -and $cur) {
    $cur.tiles.Add($e)
    if ($null -eq $cur.firstTileT) { $cur.firstTileT = $e.t }
  } elseif ($e.k -eq 'done' -and $cur) {
    $cur.doneT = $e.t
  } elseif ($e.k -eq 'snap' -and $cur) {
    $cur.snapT = $e.t
    $gestures.Add($cur); $cur = $null
  }
}
if ($cur) { $gestures.Add($cur) }

Say ""
Say ("=== zoom gestures found: " + $gestures.Count + " ===") "Cyan"

$allIntervals = New-Object System.Collections.Generic.List[double]
$allTotals = New-Object System.Collections.Generic.List[double]
$allFirst = New-Object System.Collections.Generic.List[double]
$idx = 0

foreach ($g in $gestures) {
  $idx++
  $fromStr = "?"
  if ($g.fromZ -ge 0) { $fromStr = "Z" + $g.fromZ }
  Say ""
  Say ("--- gesture #" + $idx + " : " + $fromStr + " -> Z" + $g.toZ + " ---") "White"
  Say ("  start t=" + $g.startT.ToString("0.000"))

  if ($g.tiles.Count -eq 0) {
    Say "  no tile downloaded (all cached, or fetch never started)" "DarkGray"
    if ($null -ne $g.snapT) { Say ("  snap  t=" + $g.snapT.ToString("0.000")) }
    continue
  }

  if ($null -ne $g.firstTileT) {
    $d = $g.firstTileT - $g.startT
    $allFirst.Add($d)
    Say ("  first tile at t=" + $g.firstTileT.ToString("0.000") + "   (+" + $d.ToString("0.000") + " s)") "Yellow"
    Say "     ^ = debounce(0.4s) + throttle + DNS + TCP connect + download of tile #1"
  }

  $prev = $null
  $i = 0
  foreach ($tt in $g.tiles) {
    $i++
    $msg = "    tile {0}  x={1} y={2} z={3}  {4} B" -f $i, $tt.x, $tt.y, $tt.z, $tt.bytes
    if ($null -ne $prev) {
      $d = $tt.t - $prev
      $allIntervals.Add($d)
      $msg += ("   gap=" + $d.ToString("0.000") + " s")
    }
    $msg += ("   t=" + $tt.t.ToString("0.000"))
    Say $msg
    $prev = $tt.t
  }

  if ($null -ne $g.doneT) {
    $d = $g.doneT - $prev
    Say ("  fetch done t=" + $g.doneT.ToString("0.000") + "   (+" + $d.ToString("0.000") + " s after last download = decode of last tile + teardown)") "Yellow"
  }
  if ($null -ne $g.snapT) {
    $total = $g.snapT - $g.startT
    $allTotals.Add($total)
    Say ("  SNAP     t=" + $g.snapT.ToString("0.000") + "   >>> TOTAL LATENCY = " + $total.ToString("0.000") + " s <<<") "Green"
  } else {
    Say "  never snapped (tiles never all became ready)" "Red"
  }
}

Say ""
Say "=== summary ===" "Cyan"
if ($allFirst.Count -gt 0) {
  Say ("  start->first tile : avg {0:N3}s  max {1:N3}s  (n={2})" -f (($allFirst|Measure-Object -Average).Average), (($allFirst|Measure-Object -Maximum).Maximum), $allFirst.Count)
}
if ($allIntervals.Count -gt 0) {
  Say ("  per-tile gap      : avg {0:N3}s  min {1:N3}s  max {2:N3}s  (n={3})" -f (($allIntervals|Measure-Object -Average).Average), (($allIntervals|Measure-Object -Minimum).Minimum), (($allIntervals|Measure-Object -Maximum).Maximum), $allIntervals.Count)
}
if ($allTotals.Count -gt 0) {
  Say ("  TOTAL LATENCY     : avg {0:N3}s  min {1:N3}s  max {2:N3}s  (n={3})" -f (($allTotals|Measure-Object -Average).Average), (($allTotals|Measure-Object -Minimum).Minimum), (($allTotals|Measure-Object -Maximum).Maximum), $allTotals.Count)
}

$bad = @($ev | Where-Object { $_.k -eq 'bad' })
if ($bad.Count -gt 0) {
  Say ""
  Say ("[!] failed tiles: " + $bad.Count) "Yellow"
  $g2 = $bad | Group-Object why | Sort-Object Count -Descending | Select-Object -First 6
  foreach ($x in $g2) { Say ("    " + $x.Count + " x  " + $x.Name) }
}

Say ""
Say "=== how to read this ===" "Cyan"
Say "  gap between two tiles = decode(prev tile) + DNS + connect + download(next tile)"
Say "  compare gap with the bytes= column: big gap on a small tile means decode dominates."

[IO.File]::WriteAllText($reportPath, $script:report.ToString(), (New-Object System.Text.UTF8Encoding($false)))
Say ""
Say ("report written: " + $reportPath) "Green"
