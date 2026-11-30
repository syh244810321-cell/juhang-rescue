# 阿里云服务器启动模板
# 运行前请在当前 PowerShell 会话设置 RESCUE_WEB_PASSWORD、MQTT_PASSWORD，
# 并确认本机 Mosquitto 监听 127.0.0.1:1883、LiveKit 监听 127.0.0.1:7880。
$ErrorActionPreference = 'Stop'

if ([string]::IsNullOrWhiteSpace($env:RESCUE_WEB_PASSWORD)) {
  throw '请先设置环境变量 RESCUE_WEB_PASSWORD，再启动公网服务。'
}
if ([string]::IsNullOrWhiteSpace($env:SERVER_SSL_KEYSTORE_PASSWORD)) {
  throw '请先设置环境变量 SERVER_SSL_KEYSTORE_PASSWORD，再启动公网服务。'
}

$env:MQTT_ENABLED = if ($env:MQTT_ENABLED) { $env:MQTT_ENABLED } else { 'true' }
$env:MQTT_BROKER = if ($env:MQTT_BROKER) { $env:MQTT_BROKER } else { 'tcp://127.0.0.1:1883' }
$env:LIVEKIT_URL = if ($env:LIVEKIT_URL) { $env:LIVEKIT_URL } else { 'ws://127.0.0.1:7880' }

java -jar '.\target\rescue-command-backend-0.0.1-SNAPSHOT.jar' `
  '--server.port=8443' `
  '--server.ssl.enabled=true' `
  '--server.ssl.key-store=keystore.p12' `
  '--server.ssl.key-store-type=PKCS12' `
  '--server.ssl.key-alias=rescue' `
  '--https.plain-port=8080'
