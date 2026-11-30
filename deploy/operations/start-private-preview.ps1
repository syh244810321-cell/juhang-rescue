param(
    [Parameter(Mandatory)][string]$Server,
    [Parameter(Mandatory)][string]$User,
    [Parameter(Mandatory)][string]$PrivateKeyPath,
    [int]$LocalPort = 14321
)
$ErrorActionPreference = 'Stop'
if ($Server -notmatch '^[A-Za-z0-9.-]+$' -or $User -notmatch '^[A-Za-z0-9_-]+$') { throw 'Invalid server/user.' }
if (-not (Test-Path -LiteralPath $PrivateKeyPath)) { throw 'Private key missing.' }
if ($LocalPort -lt 1024 -or $LocalPort -gt 65535) { throw 'Invalid local port.' }
if (Get-NetTCPConnection -State Listen -LocalPort $LocalPort -ErrorAction SilentlyContinue) { throw 'Preview port occupied; do not stop another process.' }
$ssh = (Get-Command ssh.exe -ErrorAction Stop).Source
$arguments = @('-N', '-i', ('"' + (Resolve-Path -LiteralPath $PrivateKeyPath).Path + '"'), '-o', 'BatchMode=yes', '-o', 'ExitOnForwardFailure=yes', '-o', 'ConnectTimeout=15', '-L', ('127.0.0.1:' + $LocalPort + ':127.0.0.1:18089'), ($User + '@' + $Server))
$process = Start-Process -FilePath $ssh -ArgumentList $arguments -WindowStyle Hidden -PassThru
Start-Sleep -Seconds 2
if ($process.HasExited) { throw 'Authorized SSH forwarding failed; inspect connection configuration.' }
[pscustomobject]@{pid=$process.Id;url=('http://127.0.0.1:' + $LocalPort + '/');scope='SSH-encrypted internal website verification; not public release or hardware call acceptance'} | ConvertTo-Json
