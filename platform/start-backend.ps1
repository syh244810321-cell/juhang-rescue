$ErrorActionPreference = 'Stop'
$requiredNames = @('SPRING_DATASOURCE_URL', 'SPRING_DATASOURCE_USERNAME', 'SPRING_DATASOURCE_PASSWORD', 'RESCUE_WEB_USERNAME', 'RESCUE_WEB_PASSWORD')
foreach ($requiredName in $requiredNames) {
    if ([string]::IsNullOrWhiteSpace([Environment]::GetEnvironmentVariable($requiredName))) {
        throw "Missing environment variable: $requiredName. Configure privately; never commit credentials."
    }
}
if ($env:SERVER_SSL_ENABLED -ne 'false' -and [string]::IsNullOrWhiteSpace($env:SERVER_SSL_KEYSTORE_PASSWORD)) {
    throw 'HTTPS requires SERVER_SSL_KEYSTORE_PASSWORD and your own trusted keystore.'
}
$releaseJar = Join-Path $PSScriptRoot 'release/rescue-command-backend.jar'
if (!(Test-Path -LiteralPath $releaseJar -PathType Leaf)) { throw 'release JAR missing; use the generated handoff package.' }
Push-Location $PSScriptRoot
try {
    & java -jar $releaseJar
    if ($LASTEXITCODE -ne 0) { throw "Backend exited with code $LASTEXITCODE" }
} finally { Pop-Location }
