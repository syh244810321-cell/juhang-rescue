$ErrorActionPreference = 'Stop'
$workspacePath = 'C:\Users\ASUS\Documents\esp32竞赛选题'
$desktopPath = 'C:\Users\ASUS\Desktop'
$backupPath = Join-Path $workspacePath 'juhang_legacy_backup_20261010'
if (Test-Path -LiteralPath $backupPath) { throw 'Legacy backup exists; inspect before running again.' }
$targets = @(
    (Join-Path $workspacePath 'juhang_team_primary_final'),
    (Join-Path $workspacePath 'juhang_aliyun_integrated_final'),
    (Join-Path $workspacePath 'juhang_aliyun_merged_v2'),
    (Join-Path $workspacePath 'juhang_aliyun_integrated_handoff_20260906.zip'),
    (Join-Path $desktopPath '炬航救援_队友主版网站与App_GISv3.1交接版_20261003'),
    (Join-Path $desktopPath '炬航救援_队友主版网站与App_GISv3.1交接版_20261003.zip'),
    (Join-Path $desktopPath '炬航救援_队友主版网站与App_GISv3.1交接版_20261003.zip.sha256.txt')
)
$resolvedTargets = @()
foreach ($target in $targets) {
    if (-not (Test-Path -LiteralPath $target)) { continue }
    $resolved = (Resolve-Path -LiteralPath $target).Path
    if ((Split-Path -Parent $resolved) -notin @($workspacePath, $desktopPath) -or $resolved -ne $target) { throw 'Unexpected source path; refusing move.' }
    if ((Get-Item -LiteralPath $resolved).Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Refusing junction/symlink.' }
    $resolvedTargets += $resolved
}
$inUse = Get-CimInstance Win32_Process | Where-Object {
    $process = $_
    $process.Name -notmatch 'powershell|pwsh' -and @($resolvedTargets | Where-Object { $process.CommandLine -and $process.CommandLine.Contains($_) }).Count -gt 0
}
if ($inUse) { throw 'Legacy project still in use; originals untouched.' }
New-Item -ItemType Directory -Path $backupPath | Out-Null
$sid = [System.Security.Principal.WindowsIdentity]::GetCurrent().User.Value
& icacls $backupPath /inheritance:r /grant:r ('*' + $sid + ':(OI)(CI)F') '*S-1-5-18:(OI)(CI)F' '*S-1-5-32-544:(OI)(CI)F' | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'Cannot protect legacy backup directory.' }
$manifest = @()
foreach ($source in $resolvedTargets) {
    $destination = Join-Path $backupPath (Split-Path -Leaf $source)
    if (-not $destination.StartsWith($backupPath + '\', [StringComparison]::OrdinalIgnoreCase)) { throw 'Destination outside legacy backup.' }
    if (Test-Path -LiteralPath $destination) { throw 'Backup name collision.' }
    $item = Get-Item -LiteralPath $source
    $hash = if (-not $item.PSIsContainer) { (Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash } else { '' }
    Move-Item -LiteralPath $source -Destination $destination
    if (-not (Test-Path -LiteralPath $destination) -or (Test-Path -LiteralPath $source)) { throw 'Move validation failed.' }
    if ($hash -and (Get-FileHash -LiteralPath $destination -Algorithm SHA256).Hash -ne $hash) { throw 'Moved file hash mismatch.' }
    $manifest += [pscustomobject]@{original=$source;backup=$destination;sha256=$hash;recoverable=$true}
}
$manifest | Export-Csv -LiteralPath (Join-Path $backupPath 'RESTORE_MANIFEST.csv') -NoTypeInformation -Encoding utf8
[pscustomobject]@{backup=$backupPath;movedItems=$manifest.Count;deletedItems=0;hardwareSourceUntouched=$true;originalIncomingPackageUntouched=$true} | ConvertTo-Json
