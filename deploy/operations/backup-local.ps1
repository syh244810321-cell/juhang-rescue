param([string]$Workspace = 'C:\Users\ASUS\Documents\esp32竞赛选题', [switch]$ResumeExisting)
$ErrorActionPreference = 'Stop'
$workspacePath = (Resolve-Path -LiteralPath $Workspace).Path
$backup = Join-Path $workspacePath 'juhang_private_migration_20261010'
if (Test-Path -LiteralPath $backup) {
    if (-not $ResumeExisting) { throw 'Private migration directory exists; inspect instead of overwriting.' }
    $unexpected = Get-ChildItem -LiteralPath $backup | Where-Object { $_.Name -notin @('local-rescue-command.sql', 'source-counts.json', 'camera', 'SHA256SUMS.txt') }
    if ($unexpected) { throw 'Unexpected private backup contents; refusing resume.' }
} else { New-Item -ItemType Directory -Path $backup | Out-Null }
$sid = [System.Security.Principal.WindowsIdentity]::GetCurrent().User.Value
& icacls $backup /inheritance:r /grant:r ('*' + $sid + ':(OI)(CI)F') '*S-1-5-18:(OI)(CI)F' '*S-1-5-32-544:(OI)(CI)F' | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'Cannot secure private backup directory.' }
if (-not $env:DB_PASSWORD) { throw 'Existing local DB_PASSWORD not configured.' }
$priorPassword = $env:MYSQL_PWD
try {
    $env:MYSQL_PWD = $env:DB_PASSWORD
    $sql = Join-Path $backup 'local-rescue-command.sql'
    if (-not (Test-Path -LiteralPath $sql)) {
        & mysqldump --host=127.0.0.1 --port=3306 --user=rescue_app --single-transaction --skip-lock-tables --no-tablespaces --set-gtid-purged=OFF --default-character-set=utf8mb4 --hex-blob ('--result-file=' + $sql) rescue_command
        if ($LASTEXITCODE -ne 0) { throw 'Database dump failed; do not use partial dump.' }
    } elseif ((Get-Content -LiteralPath $sql -Tail 1) -notmatch '^-- Dump completed') { throw 'Existing dump is incomplete; refusing to use it.' }
    $tables = & mysql --host=127.0.0.1 --port=3306 --user=rescue_app --database=rescue_command --batch --skip-column-names --execute="SELECT table_name FROM information_schema.tables WHERE table_schema='rescue_command' AND table_type='BASE TABLE' ORDER BY table_name"
    if ($LASTEXITCODE -ne 0) { throw 'Cannot inspect source tables.' }
    $counts = @{}
    foreach ($table in $tables) {
        if ($table -notmatch '^[A-Za-z0-9_]+$') { throw 'Unexpected table identifier.' }
        $queryArgument = '--execute=SELECT COUNT(*) FROM ' + $table
        $count = & mysql --host=127.0.0.1 --port=3306 --user=rescue_app --database=rescue_command --batch --skip-column-names $queryArgument
        if ($LASTEXITCODE -ne 0) { throw 'Cannot count a source table.' }
        $counts[$table] = [long]$count
    }
    $counts | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $backup 'source-counts.json') -Encoding utf8
} finally { $env:MYSQL_PWD = $priorPassword }
$camera = Join-Path $backup 'camera'
New-Item -ItemType Directory -Path $camera -Force | Out-Null
$sources = @('救援头盔\协同指挥平台\backend\data\camera', 'juhang_aliyun_integrated_final\backend\data\camera', 'juhang_team_primary_final\backend\data\camera')
foreach ($relative in $sources) {
    $source = Join-Path $workspacePath $relative
    if (-not (Test-Path -LiteralPath $source)) { continue }
    foreach ($item in Get-ChildItem -LiteralPath $source -File -Recurse) {
        $destination = Join-Path $camera ([IO.Path]::GetRelativePath($source, $item.FullName))
        if (Test-Path -LiteralPath $destination) {
            if ((Get-FileHash -LiteralPath $destination).Hash -ne (Get-FileHash -LiteralPath $item.FullName).Hash) { throw 'Image name collision; originals untouched.' }
        } else {
            New-Item -ItemType Directory -Path (Split-Path -Parent $destination) -Force | Out-Null
            Copy-Item -LiteralPath $item.FullName -Destination $destination
        }
    }
}
Get-ChildItem -LiteralPath $backup -Recurse -File | Where-Object { $_.Name -ne 'SHA256SUMS.txt' } | ForEach-Object {
    (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash + '  ' + [IO.Path]::GetRelativePath($backup, $_.FullName)
} | Set-Content -LiteralPath (Join-Path $backup 'SHA256SUMS.txt') -Encoding utf8
[pscustomobject]@{privateBackup=$backup;tables=$counts.Count;cameraFiles=(Get-ChildItem -LiteralPath $camera -File -Recurse).Count;sourceDatabaseUntouched=$true} | ConvertTo-Json
