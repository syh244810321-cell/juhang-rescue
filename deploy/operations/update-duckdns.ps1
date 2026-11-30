param(
    [Parameter(Mandatory=$true)][string]$CredentialScreenshot,
    [Parameter(Mandatory=$true)][string]$AuditPath,
    [switch]$Execute
)
# User-authorized single-domain change. OCR runs locally; screenshot/token are never printed or copied.
$ErrorActionPreference = 'Stop'
trap { Write-Output 'DuckDNS operation failed; credential and request URL withheld.'; exit 1 }
$taskDomain = 'juhangrescue.duckdns.org'
$taskNewIp = '120.26.52.141'
if (-not (Test-Path -LiteralPath $CredentialScreenshot -PathType Leaf)) { throw 'Screenshot missing' }
Add-Type -AssemblyName System.Runtime.WindowsRuntime
$null = [Windows.Storage.StorageFile, Windows.Storage, ContentType=WindowsRuntime]
$null = [Windows.Storage.Streams.IRandomAccessStream, Windows.Storage.Streams, ContentType=WindowsRuntime]
$null = [Windows.Graphics.Imaging.BitmapDecoder, Windows.Graphics.Imaging, ContentType=WindowsRuntime]
$null = [Windows.Graphics.Imaging.SoftwareBitmap, Windows.Graphics.Imaging, ContentType=WindowsRuntime]
$null = [Windows.Media.Ocr.OcrEngine, Windows.Foundation, ContentType=WindowsRuntime]
$null = [Windows.Media.Ocr.OcrResult, Windows.Foundation, ContentType=WindowsRuntime]
$taskAsyncMethod = [System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object {
    $_.Name -eq 'AsTask' -and $_.IsGenericMethod -and $_.GetParameters().Count -eq 1 -and
    $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1'
} | Select-Object -First 1
function Wait-TaskWinRt($Operation, [Type]$ResultType) {
    $taskWait = $taskAsyncMethod.MakeGenericMethod($ResultType).Invoke($null, @($Operation))
    return $taskWait.GetAwaiter().GetResult()
}
$taskFile = Wait-TaskWinRt ([Windows.Storage.StorageFile]::GetFileFromPathAsync($CredentialScreenshot)) ([Windows.Storage.StorageFile])
$taskStream = Wait-TaskWinRt ($taskFile.OpenAsync([Windows.Storage.FileAccessMode]::Read)) ([Windows.Storage.Streams.IRandomAccessStream])
$taskDecoder = Wait-TaskWinRt ([Windows.Graphics.Imaging.BitmapDecoder]::CreateAsync($taskStream)) ([Windows.Graphics.Imaging.BitmapDecoder])
$taskBitmap = Wait-TaskWinRt ($taskDecoder.GetSoftwareBitmapAsync()) ([Windows.Graphics.Imaging.SoftwareBitmap])
$taskEngine = [Windows.Media.Ocr.OcrEngine]::TryCreateFromUserProfileLanguages()
if ($null -eq $taskEngine) { throw 'Local OCR unavailable' }
$taskResult = Wait-TaskWinRt ($taskEngine.RecognizeAsync($taskBitmap)) ([Windows.Media.Ocr.OcrResult])
$taskText = $taskResult.Text
if ($taskText -notmatch '(?i)duck\s*dns|duckdns\.org' -or $taskText -notmatch '(?i)juhangrescue') { throw 'Not the expected DuckDNS screenshot' }
$taskTokens = @([regex]::Matches($taskText, '(?i)\b[0-9a-f]{8}\s*-\s*[0-9a-f]{4}\s*-\s*[0-9a-f]{4}\s*-\s*[0-9a-f]{4}\s*-\s*[0-9a-f]{12}\b') | ForEach-Object { $_.Value -replace '\s','' } | Select-Object -Unique)
if ($taskTokens.Count -ne 1) { throw 'No unique unambiguous token; no update performed' }
Write-Output 'Local screenshot validated; exactly one credential found. Value withheld.'
if (-not $Execute) { exit 0 }
$taskBefore = @(Resolve-DnsName $taskDomain -Type A | Where-Object IPAddress | Select-Object -ExpandProperty IPAddress)
$taskIpv6 = @(Resolve-DnsName $taskDomain -Type AAAA -ErrorAction SilentlyContinue | Where-Object IPAddress)
if ($taskIpv6.Count -gt 0) { throw 'IPv6 record present; inspect before switching' }
if (Test-Path -LiteralPath $AuditPath) { throw 'Existing audit record; refusing overwrite' }
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
$taskUri = 'https://www.duckdns.org/update?domains=juhangrescue&token=' + [uri]::EscapeDataString($taskTokens[0]) + '&ip=' + $taskNewIp + '&verbose=true'
$taskReply = Invoke-WebRequest -UseBasicParsing -Uri $taskUri -MaximumRedirection 0 -TimeoutSec 30
$taskLines = @($taskReply.Content.Trim() -split '\r?\n')
if ($taskLines[0] -ne 'OK' -or $taskLines[1].Trim() -ne $taskNewIp) { throw 'Provider did not confirm update' }
$taskAudit = [ordered]@{domain=$taskDomain; oldIPv4=$taskBefore; requestedIPv4=$taskNewIp; providerConfirmed=$true;
    time=(Get-Date).ToString('o'); publicHttpsReady=$false; credentialsStored=$false; otherDomainsChanged=$false}
$taskAudit | ConvertTo-Json | Out-File -LiteralPath $AuditPath -Encoding UTF8
$taskTokens = $null; $taskText = $null; $taskResult = $null; $taskUri = $null
Write-Output 'DuckDNS confirmed requested IPv4 update. Only juhangrescue was changed; no credentials saved.'
